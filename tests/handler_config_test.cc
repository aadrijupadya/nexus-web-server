
#include <gtest/gtest.h>

#include <sstream>
#include <stdexcept>
#include <string>

#include "config_parser.h"
#include "handler_config.h"

namespace {

NginxConfig ParseConfig(const std::string& text) {
    std::istringstream input(text);
    NginxConfig config;
    NginxConfigParser parser;

    if (!parser.Parse(&input, &config)) {
        throw std::runtime_error("Failed to parse test config");
    }

    return config;
}

std::string MakeRequest(const std::string& path) {
    return "GET " + path + " HTTP/1.1\r\nHost: localhost\r\n\r\n";
}

}  // namespace

TEST(HandlerConfigTest, CreatesEchoHandler) {
    auto config = ParseConfig(R"(
        location /echo {
            handler EchoHandler;
        }
    )");

    auto router = BuildRouter(config);
    auto response = router->HandleRequest(MakeRequest("/echo"));

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("GET /echo"), std::string::npos);
}

TEST(HandlerConfigTest, SupportsMultipleLocations) {
    auto config = ParseConfig(R"(
        location /echo {
            handler EchoHandler;
        }

        location /debug {
            handler EchoHandler;
        }
    )");

    auto router = BuildRouter(config);

    EXPECT_NE(router->HandleRequest(MakeRequest("/echo")).find("200 OK"),
              std::string::npos);
    EXPECT_NE(router->HandleRequest(MakeRequest("/debug")).find("200 OK"),
              std::string::npos);
    EXPECT_NE(router->HandleRequest(MakeRequest("/missing")).find("404 Not Found"),
              std::string::npos);
}

TEST(HandlerConfigTest, RejectsUnknownHandler) {
    auto config = ParseConfig(R"(
        location /test {
            handler UnknownHandler;
        }
    )");

    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsMissingHandler) {
    auto config = ParseConfig(R"(
        location /test {
        }
    )");

    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsInvalidLocationPath) {
    auto config = ParseConfig(R"(
        location test {
            handler EchoHandler;
        }
    )");

    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsDuplicateHandlers) {
    auto config = ParseConfig(R"(
        location /test {
            handler EchoHandler;
            handler EchoHandler;
        }
    )");

    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsMalformedLocationBlock) {
    auto config = ParseConfig(R"(
        location {
            handler EchoHandler;
        }
    )");

    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}
