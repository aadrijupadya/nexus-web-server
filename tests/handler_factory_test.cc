#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unistd.h>

#include "config_parser.h"
#include "handler_factory.h"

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

// The location block passed to the factory, without the "handler"
// directive itself (BuildRouter validates that directive).
NginxConfig ParseLocationBlock(const std::string& text) {
    auto config = ParseConfig("location /x {\n" + text + "\n}\n");
    return *config.statements_[0]->child_block_;
}

Request MakeRequest(const std::string& path) {
    Request request{http::verb::get, path, 11};
    request.set(http::field::host, "localhost");
    return request;
}

// True if creating the handler throws a runtime_error whose message
// names the given text.
bool CreateFailsWith(const std::string& handler_type,
                     const std::string& location,
                     const NginxConfig& block,
                     const std::string& expected) {
    try {
        CreateHandler(handler_type, location, block);
    } catch (const std::runtime_error& e) {
        return std::string(e.what()).find(expected) != std::string::npos;
    }
    return false;
}

// A temporary static root with two known files.
class TempRoot {
 public:
  TempRoot() {
    char pattern[] = "/tmp/factory_test_XXXXXX";
    root_ = mkdtemp(pattern);
    std::ofstream out(root_ + "/hello.txt");
    out << "factory hello";
    std::ofstream out2(root_ + "/other.txt");
    out2 << "factory other";
  }

  ~TempRoot() {
    std::remove((root_ + "/hello.txt").c_str());
    std::remove((root_ + "/other.txt").c_str());
    rmdir(root_.c_str());
  }

  const std::string& root() const { return root_; }

 private:
  std::string root_;
};

}  // namespace

TEST(HandlerFactoryTest, CreatesEchoHandler) {
    auto block = ParseLocationBlock("");
    auto handler = CreateHandler("echo", "/echo", block);

    Response response = handler->handle_request(MakeRequest("/echo"));
    EXPECT_EQ(response.result(), http::status::ok);
    EXPECT_NE(response.body().find("GET /echo"), std::string::npos);
}

TEST(HandlerFactoryTest, CreatesStaticHandler) {
    TempRoot temp;
    auto block = ParseLocationBlock("root " + temp.root() + ";");
    auto handler = CreateHandler("static", "/static", block);

    Response response =
        handler->handle_request(MakeRequest("/static/hello.txt"));
    EXPECT_EQ(response.result(), http::status::ok);
    EXPECT_NE(response.body().find("factory hello"), std::string::npos);
}

TEST(HandlerFactoryTest, CreatesCrudHandler) {
    TempRoot temp;
    auto block = ParseLocationBlock("data_path " + temp.root() + ";");
    auto handler = CreateHandler("crud", "/api", block);

    Response response = handler->handle_request(MakeRequest("/api/Shoes"));
    EXPECT_EQ(response.result(), http::status::ok);
    EXPECT_EQ(response.body(), "[]");
}

TEST(HandlerFactoryTest, CrudRequiresDataPath) {
    auto block = ParseLocationBlock("");
    EXPECT_TRUE(CreateFailsWith("crud", "/api", block, "data_path"));
}

TEST(HandlerFactoryTest, CreatesNotFoundHandler) {
    auto block = ParseLocationBlock("");
    auto handler = CreateHandler("not_found", "/", block);

    Response response = handler->handle_request(MakeRequest("/missing"));
    EXPECT_EQ(response.result(), http::status::not_found);
    EXPECT_EQ(response[http::field::content_type], "text/plain");
    EXPECT_EQ(
        std::stoull(std::string(response[http::field::content_length])),
        response.body().size());
    EXPECT_EQ(response.body(), "404 Not Found\n");
}

TEST(HandlerFactoryTest, RejectsUnknownHandlerType) {
    auto block = ParseLocationBlock("");
    EXPECT_TRUE(CreateFailsWith("bogus", "/x", block, "bogus"));
    EXPECT_TRUE(CreateFailsWith("bogus", "/x", block, "/x"));
    // The old class-style names are not aliases.
    EXPECT_TRUE(CreateFailsWith("EchoHandler", "/x", block, "EchoHandler"));
    EXPECT_TRUE(
        CreateFailsWith("StaticFileHandler", "/x", block, "StaticFileHandler"));
}

TEST(HandlerFactoryTest, EchoRejectsRoot) {
    auto block = ParseLocationBlock("root /tmp;");
    EXPECT_TRUE(CreateFailsWith("echo", "/echo", block, "/echo"));
}

TEST(HandlerFactoryTest, EchoRejectsUnsupportedOption) {
    auto block = ParseLocationBlock("bogus x;");
    EXPECT_TRUE(CreateFailsWith("echo", "/echo", block, "bogus"));
}

TEST(HandlerFactoryTest, StaticRequiresRoot) {
    auto block = ParseLocationBlock("");
    EXPECT_TRUE(CreateFailsWith("static", "/static", block, "/static"));
}

TEST(HandlerFactoryTest, StaticRejectsBlankRoot) {
    auto empty_quoted = ParseLocationBlock("root \"\";");
    EXPECT_TRUE(
        CreateFailsWith("static", "/static", empty_quoted, "/static"));

    auto single_quoted = ParseLocationBlock("root '';");
    EXPECT_TRUE(
        CreateFailsWith("static", "/static", single_quoted, "/static"));
}

TEST(HandlerFactoryTest, StaticRejectsDuplicateRoot) {
    auto block = ParseLocationBlock("root /tmp;\nroot /var;");
    EXPECT_TRUE(CreateFailsWith("static", "/static", block, "/static"));
}

TEST(HandlerFactoryTest, StaticRejectsMalformedRoot) {
    auto block = ParseLocationBlock("root;");
    EXPECT_TRUE(CreateFailsWith("static", "/static", block, "/static"));

    auto too_many = ParseLocationBlock("root /tmp /var;");
    EXPECT_TRUE(CreateFailsWith("static", "/static", too_many, "/static"));
}

// The root directive must be a plain statement. This goes through the
// real config parser, so the test covers both the parsed AST shape
// (a root statement with a child block) and the factory's validation.
TEST(HandlerFactoryTest, StaticRejectsRootWithChildBlock) {
    auto config = ParseConfig(
        "location /static {\n  handler static;\n  root ./www {}\n}\n");
    const NginxConfig& block = *config.statements_[0]->child_block_;
    EXPECT_TRUE(CreateFailsWith("static", "/static", block, "/static"));
}

TEST(HandlerFactoryTest, StaticRejectsUnsupportedOption) {
    auto block = ParseLocationBlock("bogus x;");
    EXPECT_TRUE(CreateFailsWith("static", "/static", block, "bogus"));
}

TEST(HandlerFactoryTest, NotFoundRejectsRoot) {
    auto block = ParseLocationBlock("root /tmp;");
    EXPECT_TRUE(CreateFailsWith("not_found", "/", block, "/"));
}

TEST(HandlerFactoryTest, CreatesHealthHandler) {
    auto block = ParseLocationBlock("");
    auto handler = CreateHandler("health", "/health", block);

    Response response = handler->handle_request(MakeRequest("/health"));
    EXPECT_EQ(response.result(), http::status::ok);
    EXPECT_EQ(response[http::field::content_type], "text/plain");
    EXPECT_EQ(response.body(), "OK");
}

TEST(HandlerFactoryTest, HealthRejectsOptions) {
    auto block = ParseLocationBlock("root /tmp;");
    EXPECT_TRUE(CreateFailsWith("health", "/health", block, "/health"));
}

TEST(HandlerFactoryTest, SameHandlerServesRepeatedRequests) {
    auto echo_block = ParseLocationBlock("");
    auto echo = CreateHandler("echo", "/echo", echo_block);

    Response first = echo->handle_request(MakeRequest("/echo/one"));
    Response second = echo->handle_request(MakeRequest("/echo/two"));
    EXPECT_NE(first.body().find("GET /echo/one"), std::string::npos);
    EXPECT_NE(second.body().find("GET /echo/two"), std::string::npos);

    TempRoot temp;
    auto static_block = ParseLocationBlock("root " + temp.root() + ";");
    auto file_handler = CreateHandler("static", "/static", static_block);

    Response hello =
        file_handler->handle_request(MakeRequest("/static/hello.txt"));
    Response other =
        file_handler->handle_request(MakeRequest("/static/other.txt"));
    EXPECT_NE(hello.body().find("factory hello"), std::string::npos);
    EXPECT_NE(other.body().find("factory other"), std::string::npos);
}
