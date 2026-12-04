#include "caching_proxy_backend.h"
#include "handler_config.h"

#include <boost/asio.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <gtest/gtest.h>

#include <future>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {

using Seconds = std::chrono::seconds;

class CachingProxyBackendTest : public testing::Test {
 protected:
  CachingProxyHandler::Forward MakeBackend(std::size_t bytes = 4096,
                                            ProxyMetricsSink sink = {}) {
    CachingProxyConfig config{"origin", 80, Seconds(1), 1024, 1, bytes, 10, 1024};
    return MakeCachingProxyBackend(config, [this](const Request& request) {
      ++calls;
      Response response{http::status::ok, 11};
      response.set(http::field::cache_control, cache_control);
      response.body() = std::string(request.target());
      return ProxyFetchResult{std::move(response), error};
    }, [this] { return now; }, CacheFreshness::WallClock::now,
       std::move(sink));
  }

  Request Get(const char* target = "/?key=1") {
    return Request{http::verb::get, target, 11};
  }

  int calls = 0;
  CacheFreshness::Clock::time_point now{};
  boost::optional<http::status> error;
  const char* cache_control = "public, max-age=10";
};

TEST_F(CachingProxyBackendTest, HitsUntilExpiryAndSeparatesQueryKeys) {
  auto serve = MakeBackend();
  EXPECT_EQ(serve(Get()).body(), "/?key=1");
  now += Seconds(9);
  EXPECT_EQ(serve(Get())[http::field::age], "9");
  EXPECT_EQ(calls, 1);
  EXPECT_EQ(serve(Get("/?key=2")).body(), "/?key=2");
  now += Seconds(1);
  EXPECT_EQ(serve(Get()).body(), "/?key=1");
  EXPECT_EQ(calls, 3);
}

TEST_F(CachingProxyBackendTest, BypassesRangeAndInvalidatesUncacheableRefresh) {
  auto serve = MakeBackend();
  serve(Get());
  auto range = Get();
  range.set(http::field::range, "bytes=0-9");
  serve(range);
  serve(Get());
  EXPECT_EQ(calls, 2);

  cache_control = "private";
  auto refresh = Get();
  refresh.set(http::field::cache_control, "no-cache");
  serve(refresh);
  serve(Get());
  EXPECT_EQ(calls, 4);
}

TEST_F(CachingProxyBackendTest, RejectsCredentialsAndHonorsOnlyIfCached) {
  auto serve = MakeBackend();
  auto request = Get();
  request.set(http::field::cookie, "private");
  EXPECT_EQ(serve(request).result(), http::status::forbidden);
  request.erase(http::field::cookie);
  request.set(http::field::cache_control, "only-if-cached");
  EXPECT_EQ(serve(request).result(), http::status::gateway_timeout);
  EXPECT_EQ(calls, 0);
  serve(Get());
  EXPECT_EQ(serve(request).result(), http::status::ok);
  EXPECT_EQ(calls, 1);
}

TEST_F(CachingProxyBackendTest, MapsFetchErrorsAndReleasesPermit) {
  auto serve = MakeBackend();
  for (auto status : {http::status::bad_gateway, http::status::gateway_timeout}) {
    error = status;
    EXPECT_EQ(serve(Get()).result(), status);
  }
  error = boost::none;
  EXPECT_EQ(serve(Get()).result(), http::status::ok);
  EXPECT_EQ(calls, 3);
}

TEST_F(CachingProxyBackendTest, ZeroBytesDisablesCaching) {
  auto serve = MakeBackend(0);
  serve(Get());
  serve(Get());
  EXPECT_EQ(calls, 2);
}

TEST(CachingProxyFactoryTest, InvalidOptionsFailDuringRouterConstruction) {
  NginxConfig config;
  NginxConfigParser parser;
  std::istringstream input("location /proxy { handler caching_proxy; }");
  ASSERT_TRUE(parser.Parse(&input, &config));
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST_F(CachingProxyBackendTest, ReturnsUnavailableWhileOriginPermitIsHeld) {
  std::vector<ProxyCacheMetrics> records;
  CachingProxyHandler::Forward serve;
  CachingProxyConfig config{"origin", 80, Seconds(1), 1024, 1, 0, 10, 1024};
  serve = MakeCachingProxyBackend(config, [&](const Request&) {
    EXPECT_EQ(serve(Get("/nested")).result(), http::status::service_unavailable);
    return ProxyFetchResult{Response{http::status::ok, 11}};
  }, CacheFreshness::Clock::now, CacheFreshness::WallClock::now,
     [&](const ProxyCacheMetrics& metrics) { records.push_back(metrics); });
  EXPECT_EQ(serve(Get()).result(), http::status::ok);
  ASSERT_EQ(records.size(), 2u);
  EXPECT_STREQ(records[0].outcome, "OVERLOADED");
  EXPECT_EQ(records[0].status, 503u);
  EXPECT_FALSE(records[0].fetched);
}

TEST_F(CachingProxyBackendTest, ReportsCacheOutcomesAndResponseStatus) {
  std::vector<ProxyCacheMetrics> records;
  auto serve = MakeBackend(4096, [&](const ProxyCacheMetrics& metrics) {
    records.push_back(metrics);
  });

  auto request = Get();
  request.set(http::field::authorization, "private");
  serve(request);
  request.erase(http::field::authorization);
  request.set(http::field::cache_control, "only-if-cached");
  serve(request);
  request.erase(http::field::cache_control);
  serve(request);
  serve(request);
  request.set(http::field::range, "bytes=0-1");
  serve(request);
  error = http::status::gateway_timeout;
  serve(request);

  ASSERT_EQ(records.size(), 6u);
  const char* outcomes[] = {"REJECTED", "UNCACHED", "MISS", "HIT", "BYPASS", "ERROR"};
  const unsigned statuses[] = {403, 504, 200, 200, 200, 504};
  const bool fetched[] = {false, false, true, false, true, true};
  for (std::size_t i = 0; i < records.size(); ++i) {
    EXPECT_STREQ(records[i].outcome, outcomes[i]);
    EXPECT_EQ(records[i].status, statuses[i]);
    EXPECT_EQ(records[i].fetched, fetched[i]);
  }
}

TEST_F(CachingProxyBackendTest, SwallowsMetricsSinkFailureDuringUnwinding) {
  CachingProxyConfig config{"origin", 80, Seconds(1), 1024, 1, 0, 10, 1024};
  auto serve = MakeCachingProxyBackend(config, [](const Request&) -> ProxyFetchResult {
    throw std::logic_error("origin failure");
  }, CacheFreshness::Clock::now, CacheFreshness::WallClock::now,
     [](const ProxyCacheMetrics& metrics) {
       EXPECT_STREQ(metrics.outcome, "ERROR");
       EXPECT_EQ(metrics.status, 500u);
       EXPECT_TRUE(metrics.fetched);
       throw std::runtime_error("metrics sink failure");
     });
  EXPECT_THROW(serve(Get()), std::logic_error);
}

TEST(CachingProxyBackendFramingTest, FramesChunkedMissAndCachedHit) {
  CachingProxyConfig config{"origin", 80, Seconds(1), 1024, 1, 4096, 10, 1024};
  int calls = 0;
  auto serve = MakeCachingProxyBackend(config, [&](const Request&) {
    ++calls;
    Response response{http::status::ok, 11};
    response.set(http::field::cache_control, "public, max-age=10");
    response.chunked(true);
    response.body() = "hello";
    return ProxyFetchResult{std::move(response)};
  });

  Request request{http::verb::get, "/", 11};
  for (int i = 0; i < 2; ++i) {
    const auto response = serve(request);
    EXPECT_EQ(response.body(), "hello");
    EXPECT_EQ(response[http::field::content_length], "5");
    EXPECT_FALSE(response.count(http::field::transfer_encoding));
  }
  EXPECT_EQ(calls, 1);

  request.set(http::field::cookie, "private");
  const auto forbidden = serve(request);
  EXPECT_EQ(forbidden.result(), http::status::forbidden);
  EXPECT_EQ(forbidden[http::field::content_length], "0");
}

TEST(CachingProxyBackendFramingTest, DoesNotStoreResponsesWithVaryOrSetCookie) {
  CachingProxyConfig config{"origin", 80, Seconds(1), 1024, 1, 4096, 10, 1024};
  for (auto field : {http::field::vary, http::field::set_cookie}) {
    int calls = 0;
    auto serve = MakeCachingProxyBackend(config, [&](const Request&) {
      ++calls;
      Response response{http::status::ok, 11};
      response.set(http::field::cache_control, "public, max-age=10");
      response.set(field, field == http::field::vary ? "Accept" : "id=1");
      return ProxyFetchResult{std::move(response)};
    });
    const Request request{http::verb::get, "/", 11};
    EXPECT_EQ(serve(request).result(), http::status::ok);
    EXPECT_EQ(serve(request).result(), http::status::ok);
    EXPECT_EQ(calls, 2);
  }
}

TEST(ProxyOriginFetchTest, ReadsHeadWithoutBodyAndAllowsOnlySelectedHeaders) {
  namespace asio = boost::asio;
  using asio::ip::tcp;
  asio::io_context io;
  tcp::acceptor acceptor(io, {asio::ip::address_v4::loopback(), 0});
  CachingProxyConfig config{"127.0.0.1", acceptor.local_endpoint().port(),
                            Seconds(2), 1024, 1, 4096, 10, 1024};
  auto origin = std::async(std::launch::async, [&] {
    tcp::socket socket(io);
    acceptor.accept(socket);
    boost::beast::flat_buffer buffer;
    Request received;
    http::read(socket, buffer, received);
    const std::string response = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n";
    asio::write(socket, asio::buffer(response));
    // Keep the socket open until the client finishes reading the HEAD.
    boost::system::error_code error;
    char byte;
    socket.read_some(asio::buffer(&byte, 1), error);
    return received;
  });

  Request request{http::verb::head, "/product", 11};
  request.set(http::field::range, "bytes=0-4");
  request.set(http::field::if_match, "etag");
  request.set(http::field::connection, "If-Match");
  request.set(http::field::cookie, "private");
  request.set(http::field::accept_language, "en");
  const auto result = MakeProxyOriginFetch(config)(request);
  EXPECT_FALSE(result.error);
  EXPECT_EQ(result.response.result(), http::status::ok);
  EXPECT_EQ(result.response[http::field::content_length], "5");
  EXPECT_TRUE(result.response.body().empty());

  const auto received = origin.get();
  EXPECT_EQ(received.method(), http::verb::head);
  EXPECT_EQ(received.target(), "/product");
  EXPECT_EQ(received[http::field::range], "bytes=0-4");
  EXPECT_FALSE(received.count(http::field::if_match));
  EXPECT_FALSE(received.count(http::field::cookie));
  EXPECT_FALSE(received.count(http::field::accept_language));
}

TEST(ProxyOriginFetchTest, RejectsBodiesBeforeResolvingOrigin) {
  CachingProxyConfig config{"invalid.invalid", 80, Seconds(1),
                            1024, 1, 4096, 10, 1024};
  Request request{http::verb::get, "/", 11};
  request.body() = "body";
  const auto result = MakeProxyOriginFetch(config)(request);
  ASSERT_TRUE(result.error);
  EXPECT_EQ(*result.error, http::status::bad_request);
}

}  // namespace
