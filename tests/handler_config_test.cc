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

std::string HandleRequest(RequestRouter& router, const std::string& path) {
  Request request{http::verb::get, path, 11};
  request.set(http::field::host, "localhost");
  Response response = router.handle_request(request);
  std::ostringstream output;
  output << response;
  return output.str();
}

bool ParseSucceeds(const std::string& text) {
  std::istringstream input(text);
  NginxConfig config;
  NginxConfigParser parser;
  return parser.Parse(&input, &config);
}

}  // namespace

TEST(HandlerConfigTest, CreatesEchoHandler) {
  auto config = ParseConfig(R"(
        location /echo {
            handler echo;
        }
    )");
  auto router = BuildRouter(config);
  auto response = HandleRequest(*router, "/echo");
  EXPECT_NE(response.find("200 OK"), std::string::npos);
  EXPECT_NE(response.find("GET /echo"), std::string::npos);
}

TEST(HandlerConfigTest, SupportsMultipleLocations) {
  auto config = ParseConfig(R"(
        location /echo {
            handler echo;
        }
        location /debug {
            handler echo;
        }
    )");
  auto router = BuildRouter(config);
  EXPECT_NE(HandleRequest(*router, "/echo").find("200 OK"), std::string::npos);
  EXPECT_NE(HandleRequest(*router, "/debug").find("200 OK"), std::string::npos);
  EXPECT_NE(HandleRequest(*router, "/missing").find("404 Not Found"), std::string::npos);
}

TEST(HandlerConfigTest, CreatesNotFoundHandler) {
  auto config = ParseConfig(R"(
        location / {
            handler not_found;
        }
    )");

  auto router = BuildRouter(config);
  auto response = HandleRequest(*router, "/anything");

  EXPECT_NE(response.find("404 Not Found"), std::string::npos);
  EXPECT_NE(response.find("Content-Type: text/plain"), std::string::npos);
  EXPECT_NE(response.find("404 Not Found\n"), std::string::npos);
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
            handler echo;
        }
    )");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsDuplicateHandlers) {
  auto config = ParseConfig(R"(
        location /test {
            handler echo;
            handler echo;
        }
    )");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsMalformedLocationBlock) {
  auto config = ParseConfig(R"(
        location {
            handler echo;
        }
    )");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, ParserRejectsUnclosedLocationBlock) {
  EXPECT_FALSE(ParseSucceeds("location /a {\n  handler echo;\n"));
}

TEST(HandlerConfigTest, ParserRejectsExtraClosingBrace) {
  EXPECT_FALSE(ParseSucceeds("location /a {\n  handler echo;\n}\n}\n"));
}

TEST(HandlerConfigTest, ParserRejectsMissingSemicolonInBlock) {
  EXPECT_FALSE(ParseSucceeds("location /a {\n  handler echo\n}\n"));
}

TEST(HandlerConfigTest, RejectsLocationWithoutBlock) {
  auto config = ParseConfig("location /a;\n");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsLocationWithExtraTokens) {
  auto config = ParseConfig("location /a /b {\n  handler echo;\n}\n");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsHandlerWithoutType) {
  auto config = ParseConfig("location /a {\n  handler;\n}\n");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsHandlerWithTooManyArguments) {
  auto config = ParseConfig(
      "location /a {\n  handler static /tmp /var;\n}\n");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

// A handler directive with a child block parses as a two-token
// statement, so the token check alone would accept it.
TEST(HandlerConfigTest, RejectsHandlerDirectiveWithChildBlock) {
  auto config = ParseConfig("location / {\n  handler not_found {}\n}\n");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

// Positional roots are no longer accepted: a static handler needs its
// root in a named "root" directive, not after the handler type.
TEST(HandlerConfigTest, RejectsPositionalRoot) {
  auto config = ParseConfig(
      "location /a {\n  handler static /tmp;\n}\n");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsRootWithoutValue) {
  auto config = ParseConfig(
      "location /a {\n  handler static;\n  root;\n}\n");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsRootWithTooManyArguments) {
  auto config = ParseConfig(
      "location /a {\n  handler static;\n  root /tmp /var;\n}\n");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsEmptyRoot) {
  auto config = ParseConfig(
      "location /a {\n  handler static;\n  root \"\";\n}\n");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, RejectsDuplicateLocationPaths) {
  auto config = ParseConfig(
      "location /echo {\n  handler echo;\n}\n"
      "location /echo {\n  handler echo;\n}\n");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(HandlerConfigTest, AcceptsRootBeforeHandler) {
  auto config = ParseConfig(
      "location /a {\n  root /tmp;\n  handler static;\n}\n");
  EXPECT_NO_THROW(BuildRouter(config));
}

TEST(HandlerConfigTest, EmptyConfigBuildsRouterThatReturns404) {
  NginxConfig config;
  auto router = BuildRouter(config);
  EXPECT_NE(HandleRequest(*router, "/echo").find("404 Not Found"),
            std::string::npos);
}

TEST(HandlerConfigTest, IgnoresNonLocationTopLevelStatements) {
  auto config = ParseConfig(
      "port 8080;\nserver_name example;\n"
      "location /echo {\n  handler echo;\n}\n");
  auto router = BuildRouter(config);
  EXPECT_NE(HandleRequest(*router, "/echo").find("200 OK"),
            std::string::npos);
}

// Directives the factory does not know are rejected instead of being
// silently ignored, so a typo fails at startup with the location.
TEST(HandlerConfigTest, RejectsUnsupportedOptionInLocation) {
    auto config = ParseConfig(
        "location /a {\n  handler echo;\n  bogus x;\n}\n");
    EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(GetPortTest, ReadsValidPort) {
  EXPECT_EQ(GetPort(ParseConfig("port 8080;\n")), 8080);
}

TEST(GetPortTest, AcceptsBoundaryPorts) {
  EXPECT_EQ(GetPort(ParseConfig("port 1;\n")), 1);
  EXPECT_EQ(GetPort(ParseConfig("port 65535;\n")), 65535);
}

TEST(GetPortTest, MissingPortReturnsMinusOne) {
  EXPECT_EQ(GetPort(ParseConfig("location /e {\n  handler echo;\n}\n")), -1);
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

TEST(GetPortTest, RejectsTrailingGarbage) {
  EXPECT_EQ(GetPort(ParseConfig("port 8080abc;\n")), -1);
}

TEST(GetPortTest, IgnoresPortWithWrongArity) {
  EXPECT_EQ(GetPort(ParseConfig("port;\n")), -1);
  EXPECT_EQ(GetPort(ParseConfig("port 8080 9090;\n")), -1);
}

// Only one top-level port is valid now; a second one rejects the config.
TEST(GetPortTest, RejectsDuplicateTopLevelPorts) {
  EXPECT_EQ(GetPort(ParseConfig("port 8080;\nport 9090;\n")), -1);
}

// Only a top-level port counts; a port inside any nested block is
// invalid, even when it is the only port in the config.
TEST(GetPortTest, RejectsPortInNestedBlock) {
  EXPECT_EQ(GetPort(ParseConfig("server {\n  port 7000;\n}\n")), -1);
  EXPECT_EQ(GetPort(ParseConfig(
      "location /e {\n  handler echo;\n  port 7000;\n}\n")), -1);
}

TEST(HandlerConfigTest, RejectsQuotedEmptyRootVariants) {
  auto single = ParseConfig(
      "location /a {\n  handler static;\n  root '';\n}\n");
  EXPECT_THROW(BuildRouter(single), std::runtime_error);

  auto inline_root = ParseConfig(
      "location /a {\n  handler static \"\";\n}\n");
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

TEST(FindPortTest, RejectsNestedPort) {
  int port = -1;
  auto config = ParseConfig("server {\n  port 7000;\n}\n");
  EXPECT_EQ(FindPort(config, &port), PortStatus::kInvalid);
}

TEST(FindPortTest, RejectsPortInsideLocationBlock) {
  int port = -1;
  auto config = ParseConfig(
      "port 8080;\nlocation /e {\n  handler echo;\n  port 9090;\n}\n");
  EXPECT_EQ(FindPort(config, &port), PortStatus::kInvalid);
}

TEST(FindPortTest, RejectsDuplicateTopLevelPorts) {
  int port = -1;
  auto config = ParseConfig("port 8080;\nport 9090;\n");
  EXPECT_EQ(FindPort(config, &port), PortStatus::kInvalid);
}

// A port statement with a child block, such as
// "port 8080 { port 9999; }", parses as a two-token statement and
// must be rejected, not accepted as port 8080.
TEST(FindPortTest, RejectsPortStatementWithChildBlock) {
  int port = -1;
  auto config = ParseConfig("port 8080 { port 9999; }\n");
  EXPECT_EQ(FindPort(config, &port), PortStatus::kInvalid);
  EXPECT_EQ(GetPort(config), -1);
}

TEST(HasRootLocationTest, DetectsRootLocation) {
  EXPECT_TRUE(HasRootLocation(ParseConfig(
      "port 8080;\nlocation / {\n  handler not_found;\n}\n")));
  EXPECT_TRUE(HasRootLocation(ParseConfig(
      "location /echo {\n  handler echo;\n}\n"
      "location / {\n  handler not_found;\n}\n")));
}

TEST(HasRootLocationTest, ReportsMissingRootLocation) {
  EXPECT_FALSE(HasRootLocation(ParseConfig(
      "port 8080;\nlocation /echo {\n  handler echo;\n}\n")));
  NginxConfig empty;
  EXPECT_FALSE(HasRootLocation(empty));
}
