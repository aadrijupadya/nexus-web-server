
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

namespace {

bool ParseSucceeds(const std::string& text) {
    std::istringstream input(text);
    NginxConfig config;
    NginxConfigParser parser;
    return parser.Parse(&input, &config);
}

}  // namespace

// Malformed blocks are rejected by the parser before BuildRouter runs.
TEST(HandlerConfigTest, ParserRejectsUnclosedLocationBlock) {
    EXPECT_FALSE(ParseSucceeds("location /a {\n  handler EchoHandler;\n"));
}

TEST(HandlerConfigTest, ParserRejectsExtraClosingBrace) {
    EXPECT_FALSE(ParseSucceeds("location /a {\n  handler EchoHandler;\n}\n}\n"));
}

TEST(HandlerConfigTest, ParserRejectsMissingSemicolonInBlock) {
    EXPECT_FALSE(ParseSucceeds("location /a {\n  handler EchoHandler\n}\n"));
}

TEST(HandlerConfigTest, RejectsLocationWithoutBlock) {
    auto config = ParseConfig("location /a;\n");
    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsLocationWithExtraTokens) {
    auto config = ParseConfig("location /a /b {\n  handler EchoHandler;\n}\n");
    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsHandlerWithoutType) {
    auto config = ParseConfig("location /a {\n  handler;\n}\n");
    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsHandlerWithTooManyArguments) {
    auto config = ParseConfig(
        "location /a {\n  handler StaticFileHandler /tmp /var;\n}\n");
    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsRootWithoutValue) {
    auto config = ParseConfig(
        "location /a {\n  handler StaticFileHandler;\n  root;\n}\n");
    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsRootWithTooManyArguments) {
    auto config = ParseConfig(
        "location /a {\n  handler StaticFileHandler;\n  root /tmp /var;\n}\n");
    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsEmptyRoot) {
    auto config = ParseConfig(
        "location /a {\n  handler StaticFileHandler;\n  root \"\";\n}\n");
    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

// Regression: the inline root used to silently replace an earlier root.
TEST(HandlerConfigTest, RejectsRootDirectiveThenInlineRoot) {
    auto config = ParseConfig(
        "location /a {\n  root /tmp;\n  handler StaticFileHandler /var;\n}\n");
    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsInlineRootThenRootDirective) {
    auto config = ParseConfig(
        "location /a {\n  handler StaticFileHandler /tmp;\n  root /var;\n}\n");
    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

// Regression: a duplicate location used to be accepted as dead config.
TEST(HandlerConfigTest, RejectsDuplicateLocationPaths) {
    auto config = ParseConfig(
        "location /echo {\n  handler EchoHandler;\n}\n"
        "location /echo {\n  handler EchoHandler;\n}\n");
    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, AcceptsRootBeforeHandler) {
    auto config = ParseConfig(
        "location /a {\n  root /tmp;\n  handler StaticFileHandler;\n}\n");
    EXPECT_NO_THROW(BuildRouter(config));
}

TEST(HandlerConfigTest, EmptyConfigBuildsRouterThatReturns404) {
    NginxConfig config;
    auto router = BuildRouter(config);
    EXPECT_NE(router->HandleRequest(MakeRequest("/echo")).find("404 Not Found"),
              std::string::npos);
}

TEST(HandlerConfigTest, IgnoresNonLocationTopLevelStatements) {
    auto config = ParseConfig(
        "port 8080;\nserver_name example;\n"
        "location /echo {\n  handler EchoHandler;\n}\n");
    auto router = BuildRouter(config);
    EXPECT_NE(router->HandleRequest(MakeRequest("/echo")).find("200 OK"),
              std::string::npos);
}

TEST(GetPortTest, ReadsValidPort) {
    EXPECT_EQ(GetPort(ParseConfig("port 8080;\n")), 8080);
}

TEST(GetPortTest, AcceptsBoundaryPorts) {
    EXPECT_EQ(GetPort(ParseConfig("port 1;\n")), 1);
    EXPECT_EQ(GetPort(ParseConfig("port 65535;\n")), 65535);
}

TEST(GetPortTest, MissingPortReturnsMinusOne) {
    EXPECT_EQ(GetPort(ParseConfig("location /e {\n  handler EchoHandler;\n}\n")), -1);
    NginxConfig empty;
    EXPECT_EQ(GetPort(empty), -1);
}

TEST(GetPortTest, RejectsOutOfRangePorts) {
    EXPECT_EQ(GetPort(ParseConfig("port 0;\n")), -1);
    EXPECT_EQ(GetPort(ParseConfig("port 65536;\n")), -1);
    EXPECT_EQ(GetPort(ParseConfig("port 99999999999;\n")), -1);
}

TEST(GetPortTest, RejectsNonNumericPorts) {
    EXPECT_EQ(GetPort(ParseConfig("port abc;\n")), -1);
    EXPECT_EQ(GetPort(ParseConfig("port -5;\n")), -1);
    EXPECT_EQ(GetPort(ParseConfig("port 80.5;\n")), -1);
}

// Regression: atoi() used to accept the numeric prefix.
TEST(GetPortTest, RejectsTrailingGarbage) {
    EXPECT_EQ(GetPort(ParseConfig("port 8080abc;\n")), -1);
}

TEST(GetPortTest, IgnoresPortWithWrongArity) {
    EXPECT_EQ(GetPort(ParseConfig("port;\n")), -1);
    EXPECT_EQ(GetPort(ParseConfig("port 8080 9090;\n")), -1);
}

TEST(GetPortTest, FirstPortStatementWins) {
    EXPECT_EQ(GetPort(ParseConfig("port 8080;\nport 9090;\n")), 8080);
}

TEST(GetPortTest, FindsPortInNestedBlock) {
    EXPECT_EQ(GetPort(ParseConfig("server {\n  port 7000;\n}\n")), 7000);
}

TEST(HandlerConfigTest, RejectsQuotedEmptyRootVariants) {
    auto single = ParseConfig(
        "location /a {\n  handler StaticFileHandler;\n  root '';\n}\n");
    EXPECT_THROW(BuildRouter(single), std::runtime_error);

    auto inline_root = ParseConfig(
        "location /a {\n  handler StaticFileHandler \"\";\n}\n");
    EXPECT_THROW(BuildRouter(inline_root), std::runtime_error);
}

TEST(FindPortTest, ReportsOkMissingAndInvalid) {
    int port = -1;
    EXPECT_EQ(FindPort(ParseConfig("port 8080;\n"), &port), PortStatus::kOk);
    EXPECT_EQ(port, 8080);

    NginxConfig empty;
    EXPECT_EQ(FindPort(empty, &port), PortStatus::kMissing);
    EXPECT_EQ(FindPort(ParseConfig("port abc;\n"), &port), PortStatus::kInvalid);
}

// Regression: an invalid nested port used to be skipped, letting a later
// valid port take effect.
TEST(FindPortTest, InvalidNestedPortIsNotMaskedByLaterValidPort) {
    int port = -1;
    auto config = ParseConfig("server {\n  port abc;\n}\nport 8080;\n");
    EXPECT_EQ(FindPort(config, &port), PortStatus::kInvalid);
    EXPECT_EQ(GetPort(config), -1);
}

TEST(FindPortTest, InvalidTopLevelPortIsNotMaskedByLaterValidPort) {
    int port = -1;
    auto config = ParseConfig("port 99999;\nport 8080;\n");
    EXPECT_EQ(FindPort(config, &port), PortStatus::kInvalid);
}

TEST(FindPortTest, WrongArityPortIsInvalidEvenWhenValidPortFollows) {
    int port = -1;
    EXPECT_EQ(FindPort(ParseConfig("port;\nport 8080;\n"), &port),
              PortStatus::kInvalid);
    EXPECT_EQ(FindPort(ParseConfig("port 80 90;\nport 8080;\n"), &port),
              PortStatus::kInvalid);
}

TEST(FindPortTest, ValidNestedPortStillFound) {
    int port = -1;
    auto config = ParseConfig("server {\n  port 7000;\n}\n");
    EXPECT_EQ(FindPort(config, &port), PortStatus::kOk);
    EXPECT_EQ(port, 7000);
}
