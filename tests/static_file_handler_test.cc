#include "static_file_handler.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <unistd.h>

namespace {

// Creates a fresh temporary root directory for one test and removes it
// (and the few files written into it) on destruction.
class StaticRoot {
 public:
  StaticRoot() {
    char pattern[] = "/tmp/static_handler_test_XXXXXX";
    root_ = mkdtemp(pattern);
  }

  ~StaticRoot() {
    for (const char* name :
         {"index.html", "hello.txt", "photo.jpg", "data.zip", "blob.bin",
          "style.css"}) {
      std::remove((root_ + "/" + name).c_str());
    }
    rmdir(root_.c_str());
  }

  void WriteFile(const std::string& name, const std::string& contents) {
    std::ofstream out(root_ + "/" + name, std::ios::binary);
    out << contents;
  }

  const std::string& root() const { return root_; }

 private:
  std::string root_;
};

std::string MakeRequest(const std::string& path) {
  return "GET " + path + " HTTP/1.1\r\nHost: localhost\r\n\r\n";
}

std::string StatusLine(const std::string& response) {
  return response.substr(0, response.find("\r\n"));
}

std::string Body(const std::string& response) {
  return response.substr(response.find("\r\n\r\n") + 4);
}

}  // namespace

TEST(StaticFileHandlerTest, ServesHtmlFileWithMimeAndBody) {
  StaticRoot root;
  root.WriteFile("index.html", "<html><body>hi</body></html>");
  StaticFileHandler handler(root.root(), "/static");

  const std::string response =
      handler.HandleRequest(MakeRequest("/static/index.html"));

  EXPECT_EQ(StatusLine(response), "HTTP/1.1 200 OK");
  EXPECT_NE(response.find("Content-Type: text/html\r\n"), std::string::npos);
  EXPECT_EQ(Body(response), "<html><body>hi</body></html>");
}

TEST(StaticFileHandlerTest, ServesIndexForPrefixRoot) {
  StaticRoot root;
  root.WriteFile("index.html", "home page");
  StaticFileHandler handler(root.root(), "/static");

  EXPECT_EQ(Body(handler.HandleRequest(MakeRequest("/static/"))),
            "home page");
  EXPECT_EQ(Body(handler.HandleRequest(MakeRequest("/static"))), "home page");
}

TEST(StaticFileHandlerTest, ServesTxtAndZipMimeTypes) {
  StaticRoot root;
  root.WriteFile("hello.txt", "plain text");
  root.WriteFile("data.zip", "PK\x03\x04 fake zip bytes");
  StaticFileHandler handler(root.root(), "/static");

  const std::string txt = handler.HandleRequest(MakeRequest("/static/hello.txt"));
  EXPECT_NE(txt.find("Content-Type: text/plain\r\n"), std::string::npos);
  EXPECT_EQ(Body(txt), "plain text");

  const std::string zip = handler.HandleRequest(MakeRequest("/static/data.zip"));
  EXPECT_NE(zip.find("Content-Type: application/zip\r\n"), std::string::npos);
}

TEST(StaticFileHandlerTest, ServesJpegBytesUnchanged) {
  StaticRoot root;
  const std::string jpeg_bytes("\xff\xd8\xff\xe0 binary \x00\x01", 14);
  root.WriteFile("photo.jpg", jpeg_bytes);
  root.WriteFile("photo.jpeg", jpeg_bytes);
  StaticFileHandler handler(root.root(), "/static");

  for (const char* name : {"photo.jpg", "photo.jpeg"}) {
    const std::string response =
        handler.HandleRequest(MakeRequest(std::string("/static/") + name));
    EXPECT_NE(response.find("Content-Type: image/jpeg\r\n"),
              std::string::npos);
    EXPECT_EQ(Body(response), jpeg_bytes);
  }
}

TEST(StaticFileHandlerTest, MimeLookupByExtension) {
  EXPECT_EQ(StaticFileHandler::MimeTypeForPath("a/b/page.html"), "text/html");
  EXPECT_EQ(StaticFileHandler::MimeTypeForPath("notes.txt"), "text/plain");
  EXPECT_EQ(StaticFileHandler::MimeTypeForPath("img.JPG"), "image/jpeg");
  EXPECT_EQ(StaticFileHandler::MimeTypeForPath("img.jpeg"), "image/jpeg");
  EXPECT_EQ(StaticFileHandler::MimeTypeForPath("pack.zip"), "application/zip");
  EXPECT_EQ(StaticFileHandler::MimeTypeForPath("style.css"), "text/css");
  EXPECT_EQ(StaticFileHandler::MimeTypeForPath("no_extension"),
            "application/octet-stream");
  EXPECT_EQ(StaticFileHandler::MimeTypeForPath("weird.xyz"),
            "application/octet-stream");
}

TEST(StaticFileHandlerTest, Returns404ForMissingFile) {
  StaticRoot root;
  StaticFileHandler handler(root.root(), "/static");

  const std::string response =
      handler.HandleRequest(MakeRequest("/static/missing.txt"));

  EXPECT_EQ(StatusLine(response), "HTTP/1.1 404 Not Found");
}

TEST(StaticFileHandlerTest, BlocksPathTraversal) {
  StaticRoot root;
  root.WriteFile("index.html", "public");
  StaticFileHandler handler(root.root(), "/static");

  for (const char* path : {"/static/../secret.txt",
                           "/static/../../etc/passwd",
                           "/static/%2e%2e/secret.txt",
                           "/static/sub/../../secret.txt"}) {
    const std::string response = handler.HandleRequest(MakeRequest(path));
    EXPECT_EQ(StatusLine(response), "HTTP/1.1 404 Not Found") << path;
  }
}

TEST(StaticFileHandlerTest, Returns404OutsideItsPrefix) {
  StaticRoot root;
  root.WriteFile("hello.txt", "hi");
  StaticFileHandler handler(root.root(), "/static");

  EXPECT_EQ(StatusLine(handler.HandleRequest(MakeRequest("/other/hello.txt"))),
            "HTTP/1.1 404 Not Found");
  // A sibling prefix that merely starts with the same text must not match.
  EXPECT_EQ(
      StatusLine(handler.HandleRequest(MakeRequest("/static2/hello.txt"))),
      "HTTP/1.1 404 Not Found");
}

TEST(StaticFileHandlerTest, IgnoresQueryString) {
  StaticRoot root;
  root.WriteFile("hello.txt", "hi");
  StaticFileHandler handler(root.root(), "/static");

  EXPECT_EQ(Body(handler.HandleRequest(MakeRequest("/static/hello.txt?v=2"))),
            "hi");
}

TEST(StaticFileHandlerTest, MultipleInstancesServeDifferentRoots) {
  StaticRoot first;
  StaticRoot second;
  first.WriteFile("hello.txt", "from first root");
  second.WriteFile("hello.txt", "from second root");
  StaticFileHandler handler1(first.root(), "/static1");
  StaticFileHandler handler2(second.root(), "/static2");

  EXPECT_EQ(Body(handler1.HandleRequest(MakeRequest("/static1/hello.txt"))),
            "from first root");
  EXPECT_EQ(Body(handler2.HandleRequest(MakeRequest("/static2/hello.txt"))),
            "from second root");
}

TEST(StaticFileHandlerTest, Returns400ForMalformedRequest) {
  StaticRoot root;
  StaticFileHandler handler(root.root(), "/static");

  EXPECT_EQ(StatusLine(handler.HandleRequest("not a request")),
            "HTTP/1.1 400 Bad Request");
}

TEST(StaticFileHandlerTest, ContentLengthMatchesBody) {
  StaticRoot root;
  root.WriteFile("hello.txt", "1234567890");
  StaticFileHandler handler(root.root(), "/static");

  const std::string response =
      handler.HandleRequest(MakeRequest("/static/hello.txt"));

  EXPECT_NE(response.find("Content-Length: 10\r\n"), std::string::npos);
  EXPECT_EQ(Body(response).size(), 10u);
}
