#include "upstream_http_client.h"

#include <boost/asio/connect.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/version.hpp>

#include <algorithm>
#include <cctype>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace beast = boost::beast;
namespace asio = boost::asio;
using tcp = asio::ip::tcp;

namespace {

// Releases one in-flight slot when the fetch finishes, whatever the
// outcome. The slot is taken only when one is free (see Fetch), so
// this never blocks.
class InflightSlot {
 public:
  InflightSlot(std::mutex& mutex, std::size_t& inflight) : mutex_(mutex), inflight_(inflight) {
    ++inflight_;
  }

  ~InflightSlot() {
    std::lock_guard<std::mutex> lock(mutex_);
    --inflight_;
  }

  InflightSlot(const InflightSlot&) = delete;
  InflightSlot& operator=(const InflightSlot&) = delete;

 private:
  std::mutex& mutex_;
  std::size_t& inflight_;
};

Response LocalError(http::status status, unsigned version, const char* text) {
  Response response{status, version};
  response.set(http::field::content_type, "text/plain");
  response.body() = text;
  response.prepare_payload();
  return response;
}

// Headers safe to forward to the origin. Everything else is dropped,
// notably Cookie, Authorization, and Proxy-Authorization, so a cached
// response can never be poisoned by one client's credentials, and
// hop-by-hop headers (Connection, Keep-Alive, TE, Trailer,
// Transfer-Encoding, Upgrade, and any header named in Connection),
// which describe the client-to-proxy hop, not the proxy-to-origin one.
bool IsForwardableRequestHeader(beast::string_view name) {
  std::string lower(name);
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  static const std::set<std::string> kAllow = {
      "accept", "accept-charset", "accept-encoding", "accept-language",
      "accept-ranges", "cache-control", "if-modified-since",
      "if-none-match", "if-range", "if-unmodified-since", "range",
      "referer", "user-agent",
  };
  return kAllow.count(lower) > 0;
}

// Hop-by-hop headers must not be returned to the client: they describe
// the origin-to-proxy hop, and the body Beast decoded is no longer
// chunked, so Transfer-Encoding would lie about the framing.
void StripHopByHopHeaders(Response& response) {
  response.erase(http::field::connection);
  response.erase(http::field::keep_alive);
  response.erase(http::field::proxy_connection);
  response.erase(http::field::te);
  response.erase(http::field::trailer);
  response.erase(http::field::transfer_encoding);
  response.erase(http::field::upgrade);
}

}  // namespace

UpstreamHttpClient::UpstreamHttpClient(std::string host, unsigned short port,
                                       std::chrono::milliseconds timeout,
                                       std::size_t max_response_bytes,
                                       std::size_t max_inflight)
    : host_(std::move(host)),
      port_(port),
      timeout_(timeout),
      max_response_bytes_(max_response_bytes),
      max_inflight_(max_inflight) {
  if (host_.empty()) {
    throw std::invalid_argument("upstream host must not be empty");
  }
  if (port_ == 0) {
    throw std::invalid_argument("upstream port must not be zero");
  }
  if (timeout_.count() <= 0) {
    throw std::invalid_argument("upstream timeout must be positive");
  }
  if (max_response_bytes_ == 0) {
    throw std::invalid_argument("max response bytes must be positive");
  }
  if (max_inflight_ == 0) {
    throw std::invalid_argument("max inflight must be positive");
  }
}

UpstreamHttpClient::UpstreamHttpClient(const CachingProxyConfig& config)
    : UpstreamHttpClient(config.upstream_host,
                         static_cast<unsigned short>(config.upstream_port),
                         config.upstream_timeout, config.max_response_bytes,
                         config.max_inflight) {
  if (config.upstream_port > 65535) {
    throw std::invalid_argument("upstream port must fit in 16 bits");
  }
}

Response UpstreamHttpClient::Fetch(const Request& request) const {
  // Fail fast at capacity: extra callers get 503 instead of waiting
  // for a slot and tying up a worker thread.
  std::unique_ptr<InflightSlot> slot;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (inflight_ >= max_inflight_) {
      return LocalError(http::status::service_unavailable,
                        request.version(), "503 Service Unavailable\n");
    }
    slot.reset(new InflightSlot(mutex_, inflight_));
  }

  // Beast stream timeouts only apply to asynchronous operations, so the
  // fetch runs as an async chain on a local io_context. One deadline
  // timer bounds the whole fetch: when it fires it closes the socket
  // and cancels the resolver, so a slow DNS lookup, connect, write, or
  // read all end promptly. Note the timer cannot interrupt the
  // underlying getaddrinfo call itself, so a pathological DNS lookup
  // may still run past the deadline; the socket/resolver are closed or
  // cancelled as soon as control returns.
  asio::io_context ioc;
  tcp::resolver resolver(ioc);
  beast::tcp_stream stream(ioc);
  asio::steady_timer deadline(ioc, timeout_);
  bool deadline_fired = false;

  Request upstream = request;
  // Keep only the safe-forward allowlist, then set Host and User-Agent.
  {
    std::vector<std::string> drop;
    for (auto const& field : upstream) {
      if (!IsForwardableRequestHeader(field.name_string())) {
        drop.push_back(std::string(field.name_string()));
      }
    }
    for (const auto& name : drop) upstream.erase(name);
  }
  upstream.erase(http::field::host);
  if (port_ == 80) {
    upstream.set(http::field::host, host_);
  } else {
    upstream.set(http::field::host, host_ + ":" + std::to_string(port_));
  }
  upstream.set(http::field::user_agent, BOOST_BEAST_VERSION_STRING);
  upstream.prepare_payload();

  beast::flat_buffer buffer;
  http::response_parser<Response::body_type> parser;
  parser.body_limit(max_response_bytes_);
  // A HEAD response has headers but no body; without skip(true) the
  // parser waits for a body that never arrives and every HEAD times out.
  if (request.method() == http::verb::head) parser.skip(true);
  boost::optional<Response> result;

  auto cancel_deadline = [&] {
    boost::system::error_code ignored;
    deadline.cancel(ignored);
  };

  deadline.async_wait([&](const boost::system::error_code& error) {
    if (error) return;  // Cancelled: the fetch already finished.
    deadline_fired = true;
    boost::system::error_code ignored;
    stream.socket().close(ignored);
    resolver.cancel();
  });

  resolver.async_resolve(
      host_, std::to_string(port_),
      [&](const boost::system::error_code& error,
          tcp::resolver::results_type endpoints) {
        if (error) {
          cancel_deadline();
          return;
        }
        stream.async_connect(
            endpoints,
            [&](const boost::system::error_code& error,
                const tcp::endpoint&) {
              if (error) {
                cancel_deadline();
                return;
              }
              http::async_write(
                  stream, upstream,
                  [&](const boost::system::error_code& error,
                      std::size_t) {
                    if (error) {
                      cancel_deadline();
                      return;
                    }
                    http::async_read(
                        stream, buffer, parser,
                        [&](const boost::system::error_code& error,
                            std::size_t) {
                          if (error) {
                            cancel_deadline();
                            return;
                          }
                          result.emplace(parser.release());
                          boost::system::error_code ignored;
                          stream.socket().shutdown(
                              tcp::socket::shutdown_both, ignored);
                          cancel_deadline();
                        });
                  });
            });
      });

  ioc.run();
  if (result) {
    // Reframe: the body Beast decoded is no longer chunked, so drop
    // hop-by-hop headers and recompute Content-Length.
    StripHopByHopHeaders(*result);
    result->prepare_payload();
    return std::move(*result);
  }
  if (deadline_fired) {
    return LocalError(http::status::gateway_timeout, request.version(),
                      "504 Gateway Timeout\n");
  }
  return LocalError(http::status::bad_gateway, request.version(),
                    "502 Bad Gateway\n");
}
