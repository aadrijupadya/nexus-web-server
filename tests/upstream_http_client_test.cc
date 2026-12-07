#include "upstream_http_client.h"

#include <boost/asio.hpp>
#include <boost/beast.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace beast = boost::beast;
namespace asio = boost::asio;
using tcp = asio::ip::tcp;

namespace {

// Minimal HTTP origin for tests: accepts connections on an ephemeral
// localhost port, reads one request, waits an optional delay, then
// writes the response from the responder callback. Each connection
// is served on its own thread so concurrent fetches really overlap.
// Connection threads are kept and joined in the destructor so none
// can outlive the origin and touch its members after destruction.
class MockOrigin {
 public:
  using Responder = std::function<Response(const Request&)>;

  explicit MockOrigin(Responder respond,
                      std::chrono::milliseconds delay =
                          std::chrono::milliseconds(0))
      : respond_(std::move(respond)),
        delay_(delay),
        acceptor_(ioc_, tcp::endpoint(tcp::v4(), 0)) {
    AcceptLoop();
    thread_ = std::thread([this] { ioc_.run(); });
  }

  ~MockOrigin() {
    boost::system::error_code ignored;
    acceptor_.close(ignored);
    ioc_.stop();
    if (thread_.joinable()) thread_.join();
    std::lock_guard<std::mutex> lock(workers_mutex_);
    for (auto& worker : workers_) {
      if (worker.joinable()) worker.join();
    }
  }

  unsigned short port() const { return acceptor_.local_endpoint().port(); }

  MockOrigin(const MockOrigin&) = delete;
  MockOrigin& operator=(const MockOrigin&) = delete;

 private:
  void AcceptLoop() {
    acceptor_.async_accept(
        [this](const boost::system::error_code& error, tcp::socket socket) {
          if (error) return;
          {
            std::lock_guard<std::mutex> lock(workers_mutex_);
            workers_.emplace_back([this, socket = std::move(socket)]() mutable {
              Serve(std::move(socket));
            });
          }
          AcceptLoop();
        });
  }

  void Serve(tcp::socket socket) {
    try {
      beast::flat_buffer buffer;
      Request request;
      http::read(socket, buffer, request);
      if (delay_.count() > 0) std::this_thread::sleep_for(delay_);
      Response response = respond_(request);
      response.prepare_payload();
      http::write(socket, response);
      boost::system::error_code ignored;
      socket.shutdown(tcp::socket::shutdown_both, ignored);
    } catch (const std::exception&) {
      // Client went away (e.g. timeout test): nothing to do.
    }
  }

  Responder respond_;
  std::chrono::milliseconds delay_;
  asio::io_context ioc_;
  tcp::acceptor acceptor_;
  std::thread thread_;
  std::mutex workers_mutex_;
  std::vector<std::thread> workers_;
};

std::unique_ptr<UpstreamHttpClient> ClientFor(
    unsigned short port,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(1000),
    std::size_t max_bytes = 1024 * 1024, std::size_t max_inflight = 16) {
  return std::unique_ptr<UpstreamHttpClient>(new UpstreamHttpClient(
      "127.0.0.1", port, timeout, max_bytes, max_inflight));
}

Request Get(const char* target) {
  return Request{http::verb::get, target, 11};
}

Response TextResponse(http::status status, const std::string& body) {
  Response response{status, 11};
  response.set(http::field::content_type, "text/plain");
  response.body() = body;
  return response;
}

// A port nothing is listening on: bind an acceptor, read its port,
// then let it close. The port could be taken by another process
// before the test connects; that race is accepted here.
unsigned short UnusedPort() {
  asio::io_context ioc;
  tcp::acceptor acceptor(ioc, tcp::endpoint(tcp::v4(), 0));
  return acceptor.local_endpoint().port();
}

TEST(UpstreamHttpClientTest, ReturnsOriginStatusBodyAndHeaders) {
  MockOrigin origin([](const Request&) {
    auto response = TextResponse(http::status::ok, "hello origin");
    response.set("X-Origin", "mock");
    return response;
  });
  auto client = ClientFor(origin.port());

  const Response response = client->Fetch(Get("/hello"));

  EXPECT_EQ(response.result(), http::status::ok);
  EXPECT_EQ(response.body(), "hello origin");
  EXPECT_EQ(response["X-Origin"], "mock");
  EXPECT_EQ(response[http::field::content_type], "text/plain");
}

TEST(UpstreamHttpClientTest, PassesOriginErrorStatusThrough) {
  MockOrigin origin(
      [](const Request&) { return TextResponse(http::status::not_found, "nope"); });
  auto client = ClientFor(origin.port());

  const Response response = client->Fetch(Get("/missing"));

  EXPECT_EQ(response.result(), http::status::not_found);
  EXPECT_EQ(response.body(), "nope");
}

TEST(UpstreamHttpClientTest, ForwardsTargetAndSetsUpstreamHost) {
  MockOrigin origin([](const Request& request) {
    return TextResponse(http::status::ok,
                        std::string(request.target()) + "|" +
                            std::string(request[http::field::host]));
  });
  auto client = ClientFor(origin.port());

  const Response response = client->Fetch(Get("/items/42?x=1"));

  EXPECT_EQ(response.result(), http::status::ok);
  EXPECT_EQ(response.body(),
            "/items/42?x=1|127.0.0.1:" + std::to_string(origin.port()));
}

TEST(UpstreamHttpClientTest, StripsHopByHopAndCredentialHeaders) {
  // The origin echoes back the headers it saw. Cookie, Authorization,
  // and hop-by-hop headers must not reach it; only safe headers do.
  MockOrigin origin([](const Request& request) {
    std::string seen;
    if (!request[http::field::cookie].empty()) seen += "cookie;";
    if (!request[http::field::authorization].empty()) seen += "auth;";
    if (!request[http::field::connection].empty()) seen += "connection;";
    if (!request[http::field::transfer_encoding].empty()) seen += "te;";
    if (!request[http::field::user_agent].empty()) {
      seen += "ua=" + std::string(request[http::field::user_agent]) + ";";
    }
    return TextResponse(http::status::ok, seen);
  });
  auto client = ClientFor(origin.port());

  Request request = Get("/hello");
  request.set(http::field::cookie, "session=abc");
  request.set(http::field::authorization, "Bearer secret");
  request.set(http::field::connection, "keep-alive");
  request.set(http::field::transfer_encoding, "chunked");
  request.set(http::field::user_agent, "curl/8.0");
  const Response response = client->Fetch(request);

  EXPECT_EQ(response.result(), http::status::ok);
  // No credential or hop-by-hop header reached the origin. User-Agent
  // is replaced by the client, so the origin sees the Beast version.
  EXPECT_EQ(response.body(),
            std::string("ua=") + BOOST_BEAST_VERSION_STRING + ";");
}

TEST(UpstreamHttpClientTest, OriginDownReturns502InsteadOfThrowing) {
  auto client = ClientFor(UnusedPort());

  const Response response = client->Fetch(Get("/hello"));

  EXPECT_EQ(response.result(), http::status::bad_gateway);
}

TEST(UpstreamHttpClientTest, BuildsFromCachingProxyConfig) {
  CachingProxyConfig config{"127.0.0.1",
                            8080,
                            std::chrono::milliseconds(250),
                            4096,
                            4,
                            0,
                            100,
                            1024};

  // Construction from a valid config must not throw.
  EXPECT_NO_THROW(UpstreamHttpClient client(config));
}

TEST(UpstreamHttpClientTest, ConfigPortAbove65535Throws) {
  CachingProxyConfig config{"127.0.0.1",
                            70000,
                            std::chrono::milliseconds(250),
                            4096,
                            4,
                            0,
                            100,
                            1024};

  EXPECT_THROW(UpstreamHttpClient client(config), std::invalid_argument);
}

TEST(UpstreamHttpClientTest, SlowOriginReturns504) {
  MockOrigin origin(
      [](const Request&) { return TextResponse(http::status::ok, "slow"); },
      std::chrono::milliseconds(500));
  auto client =
      ClientFor(origin.port(), std::chrono::milliseconds(100));

  const Response response = client->Fetch(Get("/slow"));

  EXPECT_EQ(response.result(), http::status::gateway_timeout);
}

TEST(UpstreamHttpClientTest, OversizedBodyReturns502) {
  MockOrigin origin([](const Request&) {
    return TextResponse(http::status::ok, std::string(100, 'x'));
  });
  auto client = ClientFor(origin.port(), std::chrono::milliseconds(5000),
                          /*max_bytes=*/16);

  const Response response = client->Fetch(Get("/big"));

  EXPECT_EQ(response.result(), http::status::bad_gateway);
}

TEST(UpstreamHttpClientTest, InflightCapReturns503InsteadOfBlocking) {
  // With max_inflight 1 and a 300ms origin, a second concurrent fetch
  // must fail fast with 503 instead of waiting for a slot.
  MockOrigin origin(
      [](const Request&) { return TextResponse(http::status::ok, "ok"); },
      std::chrono::milliseconds(300));
  auto client = ClientFor(origin.port(), std::chrono::milliseconds(5000),
                          1024 * 1024, /*max_inflight=*/1);

  std::atomic<int> ok_count{0};
  std::atomic<int> unavailable_count{0};
  auto fetch_once = [&] {
    const auto status = client->Fetch(Get("/slow")).result();
    if (status == http::status::ok) {
      ++ok_count;
    } else if (status == http::status::service_unavailable) {
      ++unavailable_count;
    }
  };
  std::thread first(fetch_once);
  std::thread second(fetch_once);
  first.join();
  second.join();

  EXPECT_EQ(ok_count.load(), 1);
  EXPECT_EQ(unavailable_count.load(), 1);
}

TEST(UpstreamHttpClientTest, InvalidArgumentsThrow) {
  EXPECT_THROW(UpstreamHttpClient("", 80, std::chrono::milliseconds(100),
                                  1024, 1),
               std::invalid_argument);
  EXPECT_THROW(UpstreamHttpClient("127.0.0.1", 0,
                                  std::chrono::milliseconds(100), 1024, 1),
               std::invalid_argument);
  EXPECT_THROW(UpstreamHttpClient("127.0.0.1", 80,
                                  std::chrono::milliseconds(0), 1024, 1),
               std::invalid_argument);
  EXPECT_THROW(UpstreamHttpClient("127.0.0.1", 80,
                                  std::chrono::milliseconds(100), 0, 1),
               std::invalid_argument);
  EXPECT_THROW(UpstreamHttpClient("127.0.0.1", 80,
                                  std::chrono::milliseconds(100), 1024, 0),
               std::invalid_argument);
}

}  // namespace
