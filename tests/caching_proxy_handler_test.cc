#include "caching_proxy_handler.h"
#include "request_router.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>

namespace {

Request Get(const char* target) {
  return Request{http::verb::get, target, 11};
}

// Backend that returns the rewritten target so tests can see what the
// origin would receive.
Response EchoTarget(const Request& request) {
  Response response{http::status::ok, request.version()};
  response.body() = std::string(request.target());
  return response;
}

Response MustNotForward(const Request&) {
  ADD_FAILURE() << "request should not reach the backend";
  return Response{};
}

// Proxy whose backend prefixes the forwarded target with a tag, so router
// tests can tell which route served a request.
std::shared_ptr<CachingProxyHandler> TaggedProxy(const std::string& prefix,
                                                 const std::string& tag) {
  return std::make_shared<CachingProxyHandler>(
      prefix, [tag](const Request& request) {
        Response response{http::status::ok, request.version()};
        response.body() = tag + " " + std::string(request.target());
        return response;
      });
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

TEST(CachingProxyHandlerTest, RootPrefixForwardsTargetUnchanged) {
  CachingProxyHandler handler("/", EchoTarget);

  EXPECT_EQ(handler.handle_request(Get("/")).body(), "/");
  EXPECT_EQ(handler.handle_request(Get("/?q=1")).body(), "/?q=1");
  EXPECT_EQ(handler.handle_request(Get("/a/b?c=1")).body(), "/a/b?c=1");
}

TEST(CachingProxyHandlerTest, NormalizesRepeatedTrailingSlashes) {
  CachingProxyHandler proxy("/proxy///", EchoTarget);
  EXPECT_EQ(proxy.handle_request(Get("/proxy/x")).body(), "/x");
  EXPECT_EQ(proxy.handle_request(Get("/proxy")).body(), "/");

  // A prefix made only of slashes collapses to the root route.
  CachingProxyHandler root("///", EchoTarget);
  EXPECT_EQ(root.handle_request(Get("/x?y=1")).body(), "/x?y=1");
}

TEST(CachingProxyHandlerTest, PreservesEncodedPathAndQueryContainingPrefix) {
  CachingProxyHandler handler("/proxy", EchoTarget);

  EXPECT_EQ(handler.handle_request(Get("/proxy/a%20b?x=%2F")).body(),
            "/a%20b?x=%2F");
  // Only the leading prefix is stripped, never a copy inside the query.
  EXPECT_EQ(handler.handle_request(Get("/proxy?next=/proxy/x")).body(),
            "/?next=/proxy/x");
}

TEST(CachingProxyHandlerTest, RejectsPathsOutsidePrefixWhenCalledDirectly) {
  CachingProxyHandler handler("/proxy", MustNotForward);

  EXPECT_EQ(handler.handle_request(Get("/other")).result(),
            http::status::not_found);
  EXPECT_EQ(handler.handle_request(Get("/prox")).result(),
            http::status::not_found);
  EXPECT_EQ(handler.handle_request(Get("/proxyx")).result(),
            http::status::not_found);
  // The prefix check uses the path only, not the query string.
  EXPECT_EQ(handler.handle_request(Get("/proxyx?to=/proxy/")).result(),
            http::status::not_found);
}

TEST(CachingProxyHandlerTest, RejectsEveryNonGetMethod) {
  CachingProxyHandler handler("/proxy", MustNotForward);

  for (const auto method : {http::verb::head, http::verb::put,
                            http::verb::delete_, http::verb::options,
                            http::verb::patch}) {
    auto request = Get("/proxy/x");
    request.method(method);
    const auto response = handler.handle_request(request);
    EXPECT_EQ(response.result(), http::status::method_not_allowed)
        << http::to_string(method);
    EXPECT_EQ(response[http::field::allow], "GET") << http::to_string(method);
  }
}

TEST(CachingProxyHandlerTest, RejectsEmptyTargetAndFragmentAfterQuery) {
  CachingProxyHandler handler("/proxy", MustNotForward);

  EXPECT_EQ(handler.handle_request(Get("")).result(),
            http::status::bad_request);
  EXPECT_EQ(handler.handle_request(Get("/proxy?q=1#top")).result(),
            http::status::bad_request);
}

TEST(CachingProxyHandlerTest, ForwardsHeadersVersionAndMethod) {
  Request seen;
  CachingProxyHandler handler("/proxy", [&seen](const Request& request) {
    seen = request;
    return Response{http::status::ok, request.version()};
  });

  Request request{http::verb::get, "/proxy/items?id=7", 10};
  request.set(http::field::accept, "application/json");
  request.set("X-Request-Id", "abc");
  handler.handle_request(request);

  EXPECT_EQ(seen.method(), http::verb::get);
  EXPECT_EQ(seen.target(), "/items?id=7");
  EXPECT_EQ(seen.version(), 10u);
  EXPECT_EQ(seen[http::field::accept], "application/json");
  EXPECT_EQ(seen["X-Request-Id"], "abc");
  // The caller's request is not modified by the rewrite.
  EXPECT_EQ(request.target(), "/proxy/items?id=7");
}

TEST(CachingProxyHandlerTest, ReturnsBackendResponseUnchanged) {
  CachingProxyHandler handler("/proxy", [](const Request& request) {
    Response response{http::status::bad_gateway, request.version()};
    response.set(http::field::cache_control, "no-store");
    response.body() = "origin down";
    return response;
  });

  const auto response = handler.handle_request(Get("/proxy/x"));
  EXPECT_EQ(response.result(), http::status::bad_gateway);
  EXPECT_EQ(response[http::field::cache_control], "no-store");
  EXPECT_EQ(response.body(), "origin down");
}

TEST(CachingProxyHandlerTest, RouterUsesLongerProxyRouteOnlyAtSegmentBoundary) {
  RequestRouter router;
  router.AddRoute("/", TaggedProxy("/", "root"));
  router.AddRoute("/api", TaggedProxy("/api", "api"));

  EXPECT_EQ(router.handle_request(Get("/api/users")).body(), "api /users");
  EXPECT_EQ(router.handle_request(Get("/api")).body(), "api /");
  EXPECT_EQ(router.handle_request(Get("/api?page=2")).body(), "api /?page=2");
  // /apiary is not under /api, so it falls back to the root proxy.
  EXPECT_EQ(router.handle_request(Get("/apiary")).body(), "root /apiary");
}

TEST(CachingProxyHandlerTest, ReportsHandlerName) {
  // [ResponseMetrics] log lines report this name for proxy requests.
  CachingProxyHandler handler("/proxy", EchoTarget);
  EXPECT_EQ(handler.HandlerName(Get("/proxy")), "CachingProxyHandler");

  RequestRouter router;
  router.AddRoute("/proxy", std::make_shared<CachingProxyHandler>(
      "/proxy", EchoTarget));
  EXPECT_EQ(router.HandlerName(Get("/proxy/x")), "CachingProxyHandler");
}

}  // namespace
