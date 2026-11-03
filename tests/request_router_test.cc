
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

    std::string HandleRequest(const std::string&) override {
        return response_;
    }

private:
    std::string response_;
};

TEST(RequestRouterTest, RoutesExactPath) {
    RequestRouter router;
    router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

    EXPECT_EQ(router.HandleRequest("GET /echo HTTP/1.1\r\n\r\n"), "echo");
}

TEST(RequestRouterTest, RoutesNestedPath) {
    RequestRouter router;
    router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

    EXPECT_EQ(router.HandleRequest("GET /echo/hello HTTP/1.1\r\n\r\n"), "echo");
}

TEST(RequestRouterTest, UsesLongestMatchingPrefix) {
    RequestRouter router;
    router.AddRoute("/static", std::make_shared<FakeHandler>("static"));
    router.AddRoute("/static/images", std::make_shared<FakeHandler>("images"));

    EXPECT_EQ(
        router.HandleRequest("GET /static/images/a.jpg HTTP/1.1\r\n\r\n"),
        "images");
}

TEST(RequestRouterTest, DoesNotMatchPartialPathSegments) {
    RequestRouter router;
    router.AddRoute("/static", std::make_shared<FakeHandler>("static"));

    EXPECT_NE(
        router.HandleRequest("GET /static2/a.txt HTTP/1.1\r\n\r\n")
            .find("404 Not Found"),
        std::string::npos);
}

TEST(RequestRouterTest, Returns404ForUnmatchedPath) {
    RequestRouter router;
    router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

    EXPECT_NE(
        router.HandleRequest("GET /missing HTTP/1.1\r\n\r\n")
            .find("404 Not Found"),
        std::string::npos);
}

TEST(RequestRouterTest, Returns400ForMalformedRequest) {
    RequestRouter router;

    EXPECT_NE(
        router.HandleRequest("INVALID REQUEST")
            .find("400 Bad Request"),
        std::string::npos);
}

TEST(RequestRouterTest, SupportsRootRoute) {
    RequestRouter router;
    router.AddRoute("/", std::make_shared<FakeHandler>("root"));

    EXPECT_EQ(router.HandleRequest("GET /anything HTTP/1.1\r\n\r\n"), "root");
}

TEST(RequestRouterTest, SupportsMultipleHandlerInstances) {
    RequestRouter router;
    router.AddRoute("/one", std::make_shared<FakeHandler>("first"));
    router.AddRoute("/two", std::make_shared<FakeHandler>("second"));

    EXPECT_EQ(router.HandleRequest("GET /one HTTP/1.1\r\n\r\n"), "first");
    EXPECT_EQ(router.HandleRequest("GET /two HTTP/1.1\r\n\r\n"), "second");
}

namespace {
std::string Get(RequestRouter& router, const std::string& path) {
    return router.HandleRequest("GET " + path + " HTTP/1.1\r\n\r\n");
}
bool Has(const std::string& s, const std::string& needle) {
    return s.find(needle) != std::string::npos;
}
}  // namespace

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
    EXPECT_TRUE(Has(Get(router, "/static3/a"), "404 Not Found"));
}

TEST(RequestRouterTest, MatchesRoutePathWithTrailingSlashInRequest) {
    RequestRouter router;
    router.AddRoute("/static", std::make_shared<FakeHandler>("static"));

    EXPECT_EQ(Get(router, "/static/"), "static");
}

// Regression: a trailing slash on the route used to never match children.
TEST(RequestRouterTest, TrailingSlashRouteMatchesChildrenAndItself) {
    RequestRouter router;
    router.AddRoute("/static/", std::make_shared<FakeHandler>("static"));

    EXPECT_EQ(Get(router, "/static/x.txt"), "static");
    EXPECT_EQ(Get(router, "/static"), "static");
}

TEST(RequestRouterTest, ParentRouteDoesNotMatchBareRequestRoot) {
    RequestRouter router;
    router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

    EXPECT_TRUE(Has(Get(router, "/"), "404 Not Found"));
}

TEST(RequestRouterTest, FirstRegisteredRouteWinsOnDuplicatePath) {
    RequestRouter router;
    router.AddRoute("/a", std::make_shared<FakeHandler>("first"));
    router.AddRoute("/a", std::make_shared<FakeHandler>("second"));

    EXPECT_EQ(Get(router, "/a"), "first");
}

// Regression: a null handler made matching depend on registration order.
TEST(RequestRouterTest, RejectsNullHandler) {
    RequestRouter router;
    EXPECT_THROW(router.AddRoute("/x", nullptr), std::invalid_argument);
}

TEST(RequestRouterTest, EmptyRouterReturns404) {
    RequestRouter router;
    EXPECT_TRUE(Has(Get(router, "/anything"), "404 Not Found"));
}

TEST(RequestRouterTest, RoutingIsCaseSensitive) {
    RequestRouter router;
    router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

    EXPECT_TRUE(Has(Get(router, "/ECHO"), "404 Not Found"));
}

TEST(RequestRouterTest, DoesNotCollapseDoubleSlash) {
    RequestRouter router;
    router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

    EXPECT_TRUE(Has(Get(router, "//echo"), "404 Not Found"));
}

TEST(RequestRouterTest, RoutesRegardlessOfMethod) {
    RequestRouter router;
    router.AddRoute("/echo", std::make_shared<FakeHandler>("echo"));

    EXPECT_EQ(router.HandleRequest("POST /echo HTTP/1.1\r\n\r\n"), "echo");
}

TEST(RequestRouterTest, Returns400ForMalformedRequestLines) {
    RequestRouter router;
    router.AddRoute("/", std::make_shared<FakeHandler>("root"));

    EXPECT_TRUE(Has(router.HandleRequest(""), "400 Bad Request"));
    EXPECT_TRUE(Has(router.HandleRequest("GET"), "400 Bad Request"));
    EXPECT_TRUE(Has(router.HandleRequest("GET /a"), "400 Bad Request"));
    EXPECT_TRUE(Has(router.HandleRequest("GET echo HTTP/1.1\r\n\r\n"),
                    "400 Bad Request"));
    EXPECT_TRUE(Has(router.HandleRequest("GET http://h/echo HTTP/1.1\r\n\r\n"),
                    "400 Bad Request"));
}

// Regression: the query string used to be treated as part of the path, so
// "/echo?x=1" returned 404 instead of reaching the "/echo" route.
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

    // A "/b" inside the query must not select the longer route.
    EXPECT_EQ(Get(router, "/a?next=/b"), "a");
    EXPECT_EQ(Get(router, "/a/b?x=1"), "ab");
}

TEST(RequestRouterTest, QueryStringKeepsPrefixBoundary) {
    RequestRouter router;
    router.AddRoute("/static", std::make_shared<FakeHandler>("static"));

    EXPECT_TRUE(Has(Get(router, "/static2?x=1"), "404 Not Found"));
}

TEST(RequestRouterTest, RootRouteMatchesBareQueryString) {
    RequestRouter router;
    router.AddRoute("/", std::make_shared<FakeHandler>("root"));

    EXPECT_EQ(Get(router, "/?x=1"), "root");
}
