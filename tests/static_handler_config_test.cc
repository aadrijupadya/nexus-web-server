
#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unistd.h>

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

// Convert a path into a typed request, dispatch it, then serialize the
// typed response so existing HTTP assertions remain unchanged.
std::string HandleRequest(RequestRouter& router, const std::string& path) {
  Request request{http::verb::get, path, 11};
  request.set(http::field::host, "localhost");

  Response response = router.handle_request(request);

  std::ostringstream output;
  output << response;
  return output.str();
}

// A temporary static root with one known file.
class TempRoot {
 public:
  TempRoot() {
    char pattern[] = "/tmp/static_config_test_XXXXXX";
    root_ = mkdtemp(pattern);
    std::ofstream out(root_ + "/hello.txt");
    out << "configured hello";
  }

  ~TempRoot() {
    std::remove((root_ + "/hello.txt").c_str());
    rmdir(root_.c_str());
  }

  const std::string& root() const { return root_; }

 private:
  std::string root_;
};

}  // namespace

TEST(StaticHandlerConfigTest, CreatesStaticHandlerWithRootDirective) {
  TempRoot temp;
  auto config = ParseConfig(
      "location /static {\n"
      "  handler StaticFileHandler;\n"
      "  root " +
      temp.root() +
      ";\n"
      "}\n");

  auto router = BuildRouter(config);
  const std::string response =
      HandleRequest(*router, "/static/hello.txt");

  EXPECT_NE(response.find("200 OK"), std::string::npos);
  EXPECT_NE(response.find("configured hello"), std::string::npos);
  EXPECT_NE(response.find("Content-Type: text/plain"), std::string::npos);
}

TEST(StaticHandlerConfigTest, AcceptsInlineRoot) {
  TempRoot temp;
  auto config = ParseConfig("location /static {\n  handler StaticFileHandler " +
                            temp.root() + ";\n}\n");

  auto router = BuildRouter(config);

  EXPECT_NE(HandleRequest(*router, "/static/hello.txt").find("200 OK"),
            std::string::npos);
}

TEST(StaticHandlerConfigTest, MultipleStaticHandlersUseDifferentRoots) {
  TempRoot first;
  TempRoot second;
  auto config = ParseConfig(
      "location /static1 {\n  handler StaticFileHandler;\n  root " +
      first.root() +
      ";\n}\n"
      "location /static2 {\n  handler StaticFileHandler;\n  root " +
      second.root() +
      ";\n}\n"
      "location /echo {\n  handler EchoHandler;\n}\n");

  auto router = BuildRouter(config);

  EXPECT_NE(HandleRequest(*router, "/static1/hello.txt").find("200 OK"),
            std::string::npos);
  EXPECT_NE(HandleRequest(*router, "/static2/hello.txt").find("200 OK"),
            std::string::npos);
  EXPECT_NE(HandleRequest(*router, "/echo").find("200 OK"),
            std::string::npos);
  EXPECT_NE(HandleRequest(*router, "/static1/missing.txt")
                .find("404 Not Found"),
            std::string::npos);
}

TEST(StaticHandlerConfigTest, RejectsStaticHandlerWithoutRoot) {
  auto config = ParseConfig(R"(
      location /static {
          handler StaticFileHandler;
      }
  )");

  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(StaticHandlerConfigTest, RejectsRootOnEchoHandler) {
  auto config = ParseConfig(R"(
      location /echo {
          handler EchoHandler;
          root /tmp;
      }
  )");

  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

TEST(StaticHandlerConfigTest, RejectsDuplicateRoot) {
  auto config = ParseConfig(R"(
      location /static {
          handler StaticFileHandler;
          root /tmp;
          root /var;
      }
  )");

  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}

// Regression: a trailing slash on the location used to make every request 404.
TEST(StaticHandlerConfigTest, TrailingSlashLocationServesFiles) {
  TempRoot temp;
  auto config = ParseConfig(
      "location /static/ {\n  handler StaticFileHandler;\n  root " +
      temp.root() + ";\n}\n");

  auto router = BuildRouter(config);
  EXPECT_NE(HandleRequest(*router, "/static/hello.txt").find("200 OK"),
            std::string::npos);
}

// Regression: location / with a static handler used to 404 everything.
TEST(StaticHandlerConfigTest, RootLocationServesFiles) {
  TempRoot temp;
  auto config = ParseConfig(
      "location / {\n  handler StaticFileHandler;\n  root " +
      temp.root() + ";\n}\n");

  auto router = BuildRouter(config);
  EXPECT_NE(HandleRequest(*router, "/hello.txt").find("200 OK"),
            std::string::npos);
}

TEST(StaticHandlerConfigTest, RejectsDuplicateLocationDifferingByTrailingSlash) {
  auto config = ParseConfig(
      "location /echo {\n  handler EchoHandler;\n}\n"
      "location /echo/ {\n  handler EchoHandler;\n}\n");
  EXPECT_THROW(BuildRouter(config), std::runtime_error);
}
