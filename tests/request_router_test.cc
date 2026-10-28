
#include "request_router.h"

#include <gtest/gtest.h>
#include <memory>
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
