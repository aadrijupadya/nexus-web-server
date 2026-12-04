#include "caching_proxy_handler.h"
#include "request_router.h"

#include <gtest/gtest.h>

namespace {

Request Get(const char* target) {
  return Request{http::verb::get, target, 11};
}

TEST(CachingProxyHandlerTest, PreservesQueryAndStripsOnePrefix) {
  CachingProxyHandler handler("/proxy", [](const Request& request) {
    Response response{http::status::ok, request.version()};
    response.body() = std::string(request.target());
    return response;
  });

  EXPECT_EQ(handler.handle_request(Get("/proxy")).body(), "/");
  EXPECT_EQ(handler.handle_request(Get("/proxy?q=1")).body(), "/?q=1");
  EXPECT_EQ(handler.handle_request(Get("/proxy/proxy?q=2")).body(), "/proxy?q=2");
}

TEST(CachingProxyHandlerTest, NormalizesTrailingSlashesInRoutePrefix) {
  RequestRouter router;
  router.AddRoute("/proxy/", std::make_shared<CachingProxyHandler>(
      "/proxy/", [](const Request& request) {
        Response response{http::status::ok, request.version()};
        response.body() = std::string(request.target());
        return response;
      }));

  const auto response = router.handle_request(Get("/proxy/products?q=1"));
  EXPECT_EQ(response.result(), http::status::ok);
  EXPECT_EQ(response.body(), "/products?q=1");
  EXPECT_EQ(router.handle_request(Get("/proxy")).body(), "/");
  EXPECT_EQ(router.handle_request(Get("/proxy/")).body(), "/");
  EXPECT_EQ(router.handle_request(Get("/proxy2")).result(),
            http::status::not_found);
}

TEST(CachingProxyHandlerTest, InvalidRequestsNeverReachBackend) {
  CachingProxyHandler handler("/proxy", [](const Request&) {
    ADD_FAILURE() << "invalid request reached the backend";
    return Response{};
  });
  EXPECT_EQ(handler.handle_request(Get("http://origin/proxy")).result(),
            http::status::bad_request);
  EXPECT_EQ(handler.handle_request(Get("/proxy/#fragment")).result(),
            http::status::bad_request);
  auto with_body = Get("/proxy");
  with_body.body() = "body";
  EXPECT_EQ(handler.handle_request(with_body).result(), http::status::bad_request);
  auto post = Get("/proxy");
  post.method(http::verb::post);
  auto response = handler.handle_request(post);
  EXPECT_EQ(response.result(), http::status::method_not_allowed);
  EXPECT_EQ(response[http::field::allow], "GET");
}

TEST(CachingProxyHandlerTest, RouterRequiresProxySegmentBoundary) {
  RequestRouter router;
  router.AddRoute("/proxy", std::make_shared<CachingProxyHandler>(
      "/proxy", [](const Request&) { return Response{http::status::ok, 11}; }));
  EXPECT_EQ(router.handle_request(Get("/proxy/v1")).result(), http::status::ok);
  EXPECT_EQ(router.handle_request(Get("/proxy2")).result(), http::status::not_found);
}

}  // namespace
