#include "caching_proxy_backend.h"

#include <boost/asio.hpp>
#include <boost/beast/core/flat_buffer.hpp>

#include <chrono>
#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "proxy_http_headers.h"

namespace {

namespace asio = boost::asio;
using asio::ip::tcp;
using Clock = std::chrono::steady_clock;
using Error = boost::system::error_code;
constexpr std::uint32_t kMaxOriginHeaderBytes = 8 * 1024;

struct Resolution {
  tcp::resolver::results_type endpoints;
  Error error;
};

// System DNS can outlive a request. Keep one lookup per route in flight
// and let each request wait only until its own deadline. The task owns its
// input and never touches a request or the route after dispatch.
class OriginResolver {
 public:
  std::shared_future<Resolution> Resolve(const CachingProxyConfig& config) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (pending_.valid() &&
        pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
      return pending_;
    }

    std::packaged_task<Resolution()> lookup(
        [host = config.upstream_host, port = config.upstream_port] {
          asio::io_context io;
          tcp::resolver resolver(io);
          Resolution result;
          result.endpoints = resolver.resolve(host, std::to_string(port),
                                              result.error);
          return result;
        });
    auto result = lookup.get_future().share();
    std::thread(std::move(lookup)).detach();
    pending_ = result;
    return result;
  }

 private:
  std::mutex mutex_;
  std::shared_future<Resolution> pending_;
};

Request MakeOriginRequest(const CachingProxyConfig& config,
                          const Request& incoming) {
  Request request{incoming.method(), incoming.target(), 11};
  auto headers = incoming.base();
  RemoveHopByHopHeaders(headers);
  // These headers only affect cache-bypassed requests. Forwarding other
  // client headers could vary an origin response independently of the key.
  for (auto field : {http::field::range, http::field::if_range,
                     http::field::if_match, http::field::if_none_match,
                     http::field::if_modified_since,
                     http::field::if_unmodified_since}) {
    const auto values = headers.equal_range(field);
    for (auto it = values.first; it != values.second; ++it) {
      request.insert(field, it->value());
    }
  }

  auto authority = config.upstream_host;
  if (authority.find(':') != std::string::npos) authority = "[" + authority + "]";
  if (config.upstream_port != 80) {
    authority += ":" + std::to_string(config.upstream_port);
  }
  request.set(http::field::host, authority);
  request.keep_alive(false);
  return request;
}

class OriginExchange {
 public:
  OriginExchange(const CachingProxyConfig& config, const Request& request)
      : config_(config), request_(MakeOriginRequest(config, request)),
        socket_(io_), timer_(io_) {}

  ProxyFetchResult Run(const tcp::resolver::results_type& endpoints,
                       Clock::time_point deadline) {
    if (Clock::now() >= deadline) {
      return {Response{}, http::status::gateway_timeout};
    }

    timer_.expires_at(deadline);
    timer_.async_wait([this](Error error) {
      if (error || done_) return;
      timed_out_ = true;
      Error ignored;
      socket_.close(ignored);
    });
    asio::async_connect(socket_, endpoints,
                       [this](Error error, const tcp::endpoint&) {
      if (!Stop(error)) Write();
    });
    io_.run();

    if (timed_out_) return {Response{}, http::status::gateway_timeout};
    if (!response_) return {Response{}, http::status::bad_gateway};
    return {std::move(*response_)};
  }

 private:
  bool Stop(Error error) {
    if (Clock::now() >= timer_.expiry()) timed_out_ = true;
    if (!error && !timed_out_) return false;
    Finish();
    return true;
  }

  void Finish() {
    done_ = true;
    timer_.cancel();
  }

  void Write() {
    http::async_write(socket_, request_, [this](Error error, std::size_t) {
      if (!Stop(error)) Read();
    });
  }

  void Read() {
    parser_.reset(new http::response_parser<http::string_body>());
    parser_->body_limit(config_.max_response_bytes);
    parser_->header_limit(kMaxOriginHeaderBytes);
    parser_->skip(request_.method() == http::verb::head);
    http::async_read(socket_, buffer_, *parser_,
                     [this](Error error, std::size_t) {
      if (Stop(error)) return;
      const auto status = parser_->get().result_int();
      if (status >= 100 && status < 200 && status != 101) {
        Read();
        return;
      }
      if (status >= 200 && status <= 599) {
        response_.reset(new Response(parser_->release()));
      }
      Finish();
    });
  }

  const CachingProxyConfig& config_;
  Request request_;
  asio::io_context io_;
  tcp::socket socket_;
  asio::steady_timer timer_;
  boost::beast::flat_buffer buffer_;
  std::unique_ptr<http::response_parser<http::string_body>> parser_;
  std::unique_ptr<Response> response_;
  bool done_ = false;
  bool timed_out_ = false;
};

}  // namespace

ProxyOriginFetch MakeProxyOriginFetch(const CachingProxyConfig& config) {
  auto resolver = std::make_shared<OriginResolver>();
  return [config, resolver](const Request& request) -> ProxyFetchResult {
    if (!request.body().empty()) {
      return {Response{}, http::status::bad_request};
    }
    if (request.method() != http::verb::get &&
        request.method() != http::verb::head) {
      return {Response{}, http::status::method_not_allowed};
    }

    // TODO: Make the handler asynchronous so this wait and the HTTP
    // exchange do not occupy the server's request worker.
    const auto deadline = Clock::now() + config.upstream_timeout;
    auto resolution = resolver->Resolve(config);
    if (resolution.wait_until(deadline) != std::future_status::ready ||
        Clock::now() >= deadline) {
      return {Response{}, http::status::gateway_timeout};
    }
    const auto& resolved = resolution.get();
    if (resolved.error) return {Response{}, http::status::bad_gateway};
    return OriginExchange(config, request).Run(resolved.endpoints, deadline);
  };
}
