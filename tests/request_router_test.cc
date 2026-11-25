
#include "request_router.h"
#include "not_found_handler.h"
#include "static_file_handler.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <gtest/gtest.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <unistd.h>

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

// A temporary static root with files written into it, removed on
// destruction.
class TempRoot {
 public:
  TempRoot() {
    char pattern[] = "/tmp/router_static_test_XXXXXX";
    const char* directory = mkdtemp(pattern);
    if (!directory) throw std::runtime_error("Cannot create static test root");
    root_ = directory;
  }

  ~TempRoot() {
    std::remove((root_ + "/index.html").c_str());
    rmdir(root_.c_str());
  }

  void WriteFile(const std::string& name, const std::string& contents) {
    std::ofstream out(root_ + "/" + name, std::ios::binary);
    if (!out) throw std::runtime_error("Cannot create test file: " + name);
    out.write(contents.data(), contents.size());
    if (!out) throw std::runtime_error("Cannot write test file: " + name);
  }

  const std::string& root() const { return root_; }

 private:
  std::string root_;
};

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

// Under literal prefix matching, /static2/a.txt starts with /static,
// so it reaches the /static handler. There is no segment-boundary rule.
TEST(RequestRouterTest, MatchesPartialPathSegments) {
  RequestRouter router;
  router.AddRoute("/static", std::make_shared<FakeHandler>("static"));

  EXPECT_EQ(Get(router, "/static2/a.txt"), "static");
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

TEST(RequestRouterTest, HandlerNameReportsMatchedHandler) {
  RequestRouter router;
  router.AddRoute("/", std::make_shared<NotFoundHandler>());
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  // FakeHandler does not override HandlerName, so it reports the default.
  EXPECT_EQ(router.HandlerName(MakeRequest("/echo/x?y=1")), "Unknown");
  EXPECT_EQ(router.HandlerName(MakeRequest("/missing")), "NotFoundHandler");
}

TEST(RequestRouterTest, HandlerNameIsNoneWithoutMatch) {
  RequestRouter router;
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  EXPECT_EQ(router.HandlerName(MakeRequest("/missing")), "None");
  EXPECT_EQ(router.HandlerName(MakeRequest("INVALID")), "None");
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

// Under literal prefix matching, /static3/a starts with /static, so it
// reaches the /static handler; /static2 is not a prefix of it.
TEST(RequestRouterTest, LiteralPrefixStaticVersusStatic2) {
  RequestRouter router;
  router.AddRoute("/static", std::make_shared<FakeHandler>("static"));
  router.AddRoute("/static2", std::make_shared<FakeHandler>("static2"));

  EXPECT_EQ(Get(router, "/static/a"), "static");
  EXPECT_EQ(Get(router, "/static2/a"), "static2");
  EXPECT_EQ(Get(router, "/static2"), "static2");
  EXPECT_EQ(Get(router, "/static3/a"), "static");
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

// The query string is stripped before matching, and under literal
// prefix matching /static2 starts with /static.
TEST(RequestRouterTest, QueryStringKeepsLiteralPrefix) {
  RequestRouter router;
  router.AddRoute("/static", std::make_shared<FakeHandler>("static"));

  EXPECT_EQ(Get(router, "/static2?x=1"), "static");
}

TEST(RequestRouterTest, RootRouteMatchesBareQueryString) {
  RequestRouter router;
  router.AddRoute("/", std::make_shared<FakeHandler>("root"));

  EXPECT_EQ(Get(router, "/?x=1"), "root");
}

// Literal prefix matching: /echo2 matches /echo, with or without a
// following path segment.
TEST(RequestRouterTest, LiteralPrefixMatchesEcho2) {
  RequestRouter router;
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  EXPECT_EQ(Get(router, "/echo2"), "echo");
  EXPECT_EQ(Get(router, "/echo2/sub"), "echo");
  EXPECT_EQ(Get(router, "/echo2?x=1"), "echo");
}

// One handler instance serves repeated requests across routes without
// being reconstructed: the call count keeps climbing on the same object.
class CountingHandler : public RequestHandler {
 public:
  Response handle_request(const Request& request) override {
    Response response{http::status::ok, request.version()};
    response.body() = "call" + std::to_string(++calls_);
    response.prepare_payload();
    return response;
  }

 private:
  int calls_ = 0;
};

TEST(RequestRouterTest, SameHandlerServesRepeatedRequestsAcrossRoutes) {
  RequestRouter router;
  auto handler = std::make_shared<CountingHandler>();
  router.AddRoute("/one", handler);
  router.AddRoute("/two", handler);

  EXPECT_EQ(Get(router, "/one"), "call1");
  EXPECT_EQ(Get(router, "/two"), "call2");
  EXPECT_EQ(Get(router, "/one"), "call3");
}

// An unmatched path with a query string still reaches the configured
// "/" handler; the query never affects selection.
TEST(RequestRouterTest, UnmatchedPathWithQueryReachesRootRoute) {
  RequestRouter router;
  router.AddRoute("/", std::make_shared<FakeHandler>("root"));
  router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

  EXPECT_EQ(Get(router, "/missing?x=1"), "root");
  EXPECT_EQ(Get(router, "/missing"), "root");
  EXPECT_EQ(Get(router, "/echo?x=1"), "echo");
}

// The router matches literal prefixes, so /static2/index.html is
// routed to the /static handler, but the static handler only serves a
// target when its prefix matches exactly or as a full path segment.
// A partial-segment match intentionally returns 404 from the handler,
// while a real file under the configured prefix still serves.
TEST(RequestRouterTest, StaticHandlerReturns404ForPartialSegmentMatch) {
  TempRoot root;
  root.WriteFile("index.html", "static index");

  RequestRouter router;
  router.AddRoute("/static",
                  std::make_shared<StaticFileHandler>(root.root(), "/static"));
  router.AddRoute("/", std::make_shared<NotFoundHandler>());

  Response partial = GetResponse(router, "/static2/index.html");
  EXPECT_EQ(partial.result(), http::status::not_found);

  Response exact = GetResponse(router, "/static/index.html");
  EXPECT_EQ(exact.result(), http::status::ok);
  EXPECT_EQ(exact.body(), "static index");
}
