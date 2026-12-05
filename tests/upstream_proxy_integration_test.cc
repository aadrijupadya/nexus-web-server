// End-to-end check that UpstreamHttpClient plugs into
// CachingProxyHandler as its forward function: the handler strips the
// route prefix, the client fetches the remainder from the origin, and
// the origin response comes back through the router.
#include "caching_proxy_handler.h"
#include "request_router.h"
#include "upstream_http_client.h"

#include <boost/asio.hpp>
#include <boost/beast.hpp>

#include <gtest/gtest.h>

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

class MockOrigin {
 public:
  explicit MockOrigin(std::function<Response(const Request&)> respond)
      : respond_(std::move(respond)),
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
      Response response = respond_(request);
      response.prepare_payload();
      http::write(socket, response);
      boost::system::error_code ignored;
      socket.shutdown(tcp::socket::shutdown_both, ignored);
    } catch (const std::exception&) {
    }
  }

  std::function<Response(const Request&)> respond_;
  asio::io_context ioc_;
  tcp::acceptor acceptor_;
  std::thread thread_;
  std::mutex workers_mutex_;
  std::vector<std::thread> workers_;
};

Request Get(const char* target) {
  return Request{http::verb::get, target, 11};
}

TEST(UpstreamProxyIntegrationTest, HandlerStripsPrefixClientFetchesOrigin) {
  MockOrigin origin([](const Request& request) {
    Response response{http::status::ok, 11};
    response.set(http::field::content_type, "text/plain");
    response.body() = std::string(request.target());
    return response;
  });
  auto client = std::make_shared<UpstreamHttpClient>(
      "127.0.0.1", origin.port(), std::chrono::milliseconds(5000),
      1024 * 1024, 16);

  RequestRouter router;
  router.AddRoute("/proxy", std::make_shared<CachingProxyHandler>(
                                "/proxy", [client](const Request& request) {
                                  return client->Fetch(request);
                                }));

  const Response response = router.handle_request(Get("/proxy/items/42?x=1"));

  EXPECT_EQ(response.result(), http::status::ok);
  EXPECT_EQ(response.body(), "/items/42?x=1");
}

TEST(UpstreamProxyIntegrationTest, OriginDownBecomes502ThroughHandler) {
  // Bind a port, read it, then close it so nothing is listening. The
  // port could be taken by another process before the test connects;
  // that race is accepted here.
  asio::io_context ioc;
  tcp::acceptor acceptor(ioc, tcp::endpoint(tcp::v4(), 0));
  const unsigned short unused_port = acceptor.local_endpoint().port();
  acceptor.close();

  auto client = std::make_shared<UpstreamHttpClient>(
      "127.0.0.1", unused_port, std::chrono::milliseconds(5000),
      1024 * 1024, 16);
  CachingProxyHandler handler("/proxy", [client](const Request& request) {
    return client->Fetch(request);
  });

  const Response response = handler.handle_request(Get("/proxy/hello"));

  EXPECT_EQ(response.result(), http::status::bad_gateway);
}

}  // namespace
