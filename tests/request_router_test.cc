
#include "request_router.h"

#include <gtest/gtest.h>
#include <memory>
#include <stdexcept>
#include <string>

// Simple handler to verify which route was selected.
class FakeHandler : public RequestHandler {
 public:
  explicit FakeHandler(const std::string& response)
      : response_(response) {}

  Response handle_request(const Request& request) override {
    Response response{http::status::ok, request.version()};
    response.body() = response_;
    response.prepare_payload();
    return response;
  }

 private:
  std::string response_;
};

namespace {

Request MakeRequest(const std::string& path,
                    http::verb method = http::verb::get) {
  Request request{method, path, 11};
  request.set(http::field::host, "localhost");
  return request;
}

Response GetResponse(RequestRouter& router, const std::string& path) {
  return router.handle_request(MakeRequest(path));
}

std::string Get(RequestRouter& router, const std::string& path) {
  return GetResponse(router, path).body();
}

bool IsStatus(RequestRouter& router, const std::string& path,
              http::status status) {
  return GetResponse(router, path).result() == status;
}

}  // namespace

TEST(RequestRouterTest, RoutesExactPath) {
  RequestRouter router;
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  EXPECT_EQ(Get(router, "/echo"), "echo");
}

TEST(RequestRouterTest, RoutesNestedPath) {
  RequestRouter router;
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  EXPECT_EQ(Get(router, "/echo/hello"), "echo");
}

TEST(RequestRouterTest, UsesLongestMatchingPrefix) {
  RequestRouter router;
  router.AddRoute("/static", std::make_shared<FakeHandler>("static"));
  router.AddRoute("/static/images", std::make_shared<FakeHandler>("images"));

  EXPECT_EQ(Get(router, "/static/images/a.jpg"), "images");
}

TEST(RequestRouterTest, DoesNotMatchPartialPathSegments) {
  RequestRouter router;
  router.AddRoute("/static", std::make_shared<FakeHandler>("static"));

  EXPECT_TRUE(IsStatus(router, "/static2/a.txt", http::status::not_found));
}

TEST(RequestRouterTest, Returns404ForUnmatchedPath) {
  RequestRouter router;
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  EXPECT_TRUE(IsStatus(router, "/missing", http::status::not_found));
}

TEST(RequestRouterTest, Returns400ForMalformedRequest) {
  RequestRouter router;

  EXPECT_TRUE(IsStatus(router, "INVALID REQUEST",
                       http::status::bad_request));
}

TEST(RequestRouterTest, SupportsRootRoute) {
  RequestRouter router;
  router.AddRoute("/", std::make_shared<FakeHandler>("root"));

  EXPECT_EQ(Get(router, "/anything"), "root");
}

TEST(RequestRouterTest, SupportsMultipleHandlerInstances) {
  RequestRouter router;
  router.AddRoute("/one", std::make_shared<FakeHandler>("first"));
  router.AddRoute("/two", std::make_shared<FakeHandler>("second"));

  EXPECT_EQ(Get(router, "/one"), "first");
  EXPECT_EQ(Get(router, "/two"), "second");
}

TEST(RequestRouterTest, LongestPrefixWinsRegardlessOfRegistrationOrder) {
  RequestRouter router;
  router.AddRoute("/static/images", std::make_shared<FakeHandler>("images"));
  router.AddRoute("/static", std::make_shared<FakeHandler>("static"));

  EXPECT_EQ(Get(router, "/static/images/a.jpg"), "images");
  EXPECT_EQ(Get(router, "/static/a.txt"), "static");
}

TEST(RequestRouterTest, RootRouteLosesToLongerPrefix) {
  RequestRouter router;
  router.AddRoute("/", std::make_shared<FakeHandler>("root"));
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  EXPECT_EQ(Get(router, "/echo"), "echo");
  EXPECT_EQ(Get(router, "/other"), "root");
}

TEST(RequestRouterTest, PrefixBoundaryStaticVersusStatic2) {
  RequestRouter router;
  router.AddRoute("/static", std::make_shared<FakeHandler>("static"));
  router.AddRoute("/static2", std::make_shared<FakeHandler>("static2"));

  EXPECT_EQ(Get(router, "/static/a"), "static");
  EXPECT_EQ(Get(router, "/static2/a"), "static2");
  EXPECT_EQ(Get(router, "/static2"), "static2");
  EXPECT_TRUE(IsStatus(router, "/static3/a", http::status::not_found));
}

TEST(RequestRouterTest, MatchesRoutePathWithTrailingSlashInRequest) {
  RequestRouter router;
  router.AddRoute("/static", std::make_shared<FakeHandler>("static"));

  EXPECT_EQ(Get(router, "/static/"), "static");
}

TEST(RequestRouterTest, TrailingSlashRouteMatchesChildrenAndItself) {
  RequestRouter router;
  router.AddRoute("/static/", std::make_shared<FakeHandler>("static"));

  EXPECT_EQ(Get(router, "/static/x.txt"), "static");
  EXPECT_EQ(Get(router, "/static"), "static");
}

TEST(RequestRouterTest, ParentRouteDoesNotMatchBareRequestRoot) {
  RequestRouter router;
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  EXPECT_TRUE(IsStatus(router, "/", http::status::not_found));
}

TEST(RequestRouterTest, FirstRegisteredRouteWinsOnDuplicatePath) {
  RequestRouter router;
  router.AddRoute("/a", std::make_shared<FakeHandler>("first"));
  router.AddRoute("/a", std::make_shared<FakeHandler>("second"));

  EXPECT_EQ(Get(router, "/a"), "first");
}

TEST(RequestRouterTest, RejectsNullHandler) {
  RequestRouter router;
  EXPECT_THROW(router.AddRoute("/x", nullptr), std::invalid_argument);
}

TEST(RequestRouterTest, EmptyRouterReturns404) {
  RequestRouter router;
  EXPECT_TRUE(IsStatus(router, "/anything", http::status::not_found));
}

TEST(RequestRouterTest, RoutingIsCaseSensitive) {
  RequestRouter router;
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  EXPECT_TRUE(IsStatus(router, "/ECHO", http::status::not_found));
}

TEST(RequestRouterTest, DoesNotCollapseDoubleSlash) {
  RequestRouter router;
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  EXPECT_TRUE(IsStatus(router, "//echo", http::status::not_found));
}

TEST(RequestRouterTest, RoutesRegardlessOfMethod) {
  RequestRouter router;
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  Response response = router.handle_request(
      MakeRequest("/echo", http::verb::post));
  EXPECT_EQ(response.body(), "echo");
}

TEST(RequestRouterTest, Returns400ForMalformedRequestLines) {
  RequestRouter router;
  router.AddRoute("/", std::make_shared<FakeHandler>("root"));

  // The session parser rejects malformed HTTP syntax before routing.
  // The router validates the target of an already parsed Request.
  EXPECT_TRUE(IsStatus(router, "", http::status::bad_request));
  EXPECT_TRUE(IsStatus(router, "echo", http::status::bad_request));
  EXPECT_TRUE(IsStatus(router, "http://h/echo",
                       http::status::bad_request));
}

TEST(RequestRouterTest, QueryStringIsIgnoredForRouting) {
  RequestRouter router;
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  EXPECT_EQ(Get(router, "/echo?x=1"), "echo");
  EXPECT_EQ(Get(router, "/echo/?x=1"), "echo");
  EXPECT_EQ(Get(router, "/echo/sub?x=1&y=2"), "echo");
  EXPECT_EQ(Get(router, "/echo#frag"), "echo");
}

TEST(RequestRouterTest, QueryStringDoesNotChangeWhichRouteMatches) {
  RequestRouter router;
  router.AddRoute("/a", std::make_shared<FakeHandler>("a"));
  router.AddRoute("/a/b", std::make_shared<FakeHandler>("ab"));

  EXPECT_EQ(Get(router, "/a?next=/b"), "a");
  EXPECT_EQ(Get(router, "/a/b?x=1"), "ab");
}

TEST(RequestRouterTest, QueryStringKeepsPrefixBoundary) {
  RequestRouter router;
  router.AddRoute("/static", std::make_shared<FakeHandler>("static"));

  EXPECT_TRUE(IsStatus(router, "/static2?x=1",
                       http::status::not_found));
}

TEST(RequestRouterTest, RootRouteMatchesBareQueryString) {
  RequestRouter router;
  router.AddRoute("/", std::make_shared<FakeHandler>("root"));

  EXPECT_EQ(Get(router, "/?x=1"), "root");
}
