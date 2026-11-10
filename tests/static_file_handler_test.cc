#include "static_file_handler.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <stdexcept>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

namespace {

// Creates a fresh temporary root directory for one test and removes it
// (and the few files written into it) on destruction.
class StaticRoot {
 public:
  StaticRoot() {
    char pattern[] = "/tmp/static_handler_test_XXXXXX";
    const char* directory = mkdtemp(pattern);
    if (!directory) throw std::runtime_error("Cannot create static test root");
    root_ = directory;
  }

  ~StaticRoot() {
    for (auto it = files_.rbegin(); it != files_.rend(); ++it) {
      std::remove((root_ + "/" + *it).c_str());
    }
    for (auto it = directories_.rbegin(); it != directories_.rend(); ++it) {
      rmdir((root_ + "/" + *it).c_str());
    }
    rmdir(root_.c_str());
  }

  void WriteFile(const std::string& name, const std::string& contents) {
    std::ofstream out(root_ + "/" + name, std::ios::binary);
    if (!out) throw std::runtime_error("Cannot create test file: " + name);
    if (std::find(files_.begin(), files_.end(), name) == files_.end()) {
      files_.push_back(name);
    }
    out.write(contents.data(), contents.size());
    if (!out) throw std::runtime_error("Cannot write test file: " + name);
  }

  void MakeSymlink(const std::string& name, const std::string& target) {
    if (symlink(target.c_str(), (root_ + "/" + name).c_str()) != 0) {
      throw std::runtime_error("Cannot create test symlink: " + name);
    }
    files_.push_back(name);
  }

  void MakeDirectory(const std::string& name) {
    if (mkdir((root_ + "/" + name).c_str(), 0700) != 0) {
      throw std::runtime_error("Cannot create test directory: " + name);
    }
    directories_.push_back(name);
  }

  const std::string& root() const { return root_; }

 private:
  std::string root_;
  std::vector<std::string> files_;
  std::vector<std::string> directories_;
};

Request MakeRequest(const std::string& path) {
  Request request{http::verb::get, path, 11};
  request.set(http::field::host, "localhost");
  return request;
}

std::string Serialize(const Response& response) {
  std::ostringstream stream;
  stream << response;
  return stream.str();
}

std::string StatusLine(const Response& response) {
  return "HTTP/" + std::to_string(response.version() / 10) + "." +
         std::to_string(response.version() % 10) + " " +
         std::to_string(response.result_int()) + " " +
         std::string(response.reason());
}

std::string Body(const Response& response) {
  return response.body();
}

}  // namespace

TEST(StaticFileHandlerTest, ServesHtmlFileWithMimeAndBody) {
  StaticRoot root;
  root.WriteFile("index.html", "<html><body>hi</body></html>");
  StaticFileHandler handler(root.root(), "/static");

  const Response response =
      handler.handle_request(MakeRequest("/static/index.html"));

  EXPECT_EQ(StatusLine(response), "HTTP/1.1 200 OK");
  EXPECT_NE(Serialize(response).find("Content-Type: text/html\r\n"), std::string::npos);
  EXPECT_EQ(Body(response), "<html><body>hi</body></html>");
}

TEST(StaticFileHandlerTest, ServesIndexForPrefixRoot) {
  StaticRoot root;
  root.WriteFile("index.html", "home page");
  StaticFileHandler handler(root.root(), "/static");

  EXPECT_EQ(Body(handler.handle_request(MakeRequest("/static/"))),
            "home page");
  EXPECT_EQ(Body(handler.handle_request(MakeRequest("/static"))), "home page");
}

TEST(StaticFileHandlerTest, ServesTxtAndZipMimeTypes) {
  StaticRoot root;
  root.WriteFile("hello.txt", "plain text");
  root.WriteFile("data.zip", "PK\x03\x04 fake zip bytes");
  StaticFileHandler handler(root.root(), "/static");

  const Response txt = handler.handle_request(MakeRequest("/static/hello.txt"));
  EXPECT_NE(Serialize(txt).find("Content-Type: text/plain\r\n"), std::string::npos);
  EXPECT_EQ(Body(txt), "plain text");

  const Response zip = handler.handle_request(MakeRequest("/static/data.zip"));
  EXPECT_NE(Serialize(zip).find("Content-Type: application/zip\r\n"), std::string::npos);
}

TEST(StaticFileHandlerTest, ServesJpegBytesUnchanged) {
  StaticRoot root;
  const std::string jpeg_bytes("\xff\xd8\xff\xe0 binary \x00\x01", 14);
  root.WriteFile("photo.jpg", jpeg_bytes);
  root.WriteFile("photo.jpeg", jpeg_bytes);
  StaticFileHandler handler(root.root(), "/static");

  for (const char* name : {"photo.jpg", "photo.jpeg"}) {
    const Response response =
        handler.handle_request(MakeRequest(std::string("/static/") + name));
    EXPECT_NE(Serialize(response).find("Content-Type: image/jpeg\r\n"),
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

  const Response response =
      handler.handle_request(MakeRequest("/static/missing.txt"));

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
    const Response response = handler.handle_request(MakeRequest(path));
    EXPECT_EQ(StatusLine(response), "HTTP/1.1 404 Not Found") << path;
  }
}

TEST(StaticFileHandlerTest, Returns404OutsideItsPrefix) {
  StaticRoot root;
  root.WriteFile("hello.txt", "hi");
  StaticFileHandler handler(root.root(), "/static");

  EXPECT_EQ(StatusLine(handler.handle_request(MakeRequest("/other/hello.txt"))),
            "HTTP/1.1 404 Not Found");
  // A sibling prefix that merely starts with the same text must not match.
  EXPECT_EQ(
      StatusLine(handler.handle_request(MakeRequest("/static2/hello.txt"))),
      "HTTP/1.1 404 Not Found");
}

TEST(StaticFileHandlerTest, IgnoresQueryString) {
  StaticRoot root;
  root.WriteFile("hello.txt", "hi");
  StaticFileHandler handler(root.root(), "/static");

  EXPECT_EQ(Body(handler.handle_request(MakeRequest("/static/hello.txt?v=2"))),
            "hi");
}

TEST(StaticFileHandlerTest, MultipleInstancesServeDifferentRoots) {
  StaticRoot first;
  StaticRoot second;
  first.WriteFile("hello.txt", "from first root");
  second.WriteFile("hello.txt", "from second root");
  StaticFileHandler handler1(first.root(), "/static1");
  StaticFileHandler handler2(second.root(), "/static2");

  EXPECT_EQ(Body(handler1.handle_request(MakeRequest("/static1/hello.txt"))),
            "from first root");
  EXPECT_EQ(Body(handler2.handle_request(MakeRequest("/static2/hello.txt"))),
            "from second root");
}

TEST(StaticFileHandlerTest, Returns400ForMalformedRequest) {
  StaticRoot root;
  StaticFileHandler handler(root.root(), "/static");

  EXPECT_EQ(StatusLine(handler.handle_request(MakeRequest("not a request"))),
            "HTTP/1.1 400 Bad Request");
}

TEST(StaticFileHandlerTest, ContentLengthMatchesBody) {
  StaticRoot root;
  root.WriteFile("hello.txt", "1234567890");
  StaticFileHandler handler(root.root(), "/static");

  const Response response =
      handler.handle_request(MakeRequest("/static/hello.txt"));

  EXPECT_NE(Serialize(response).find("Content-Length: 10\r\n"), std::string::npos);
  EXPECT_EQ(Body(response).size(), 10u);
}

TEST(StaticFileHandlerTest, ServesEmptyAndBinaryFilesWithExactHeaders) {
  StaticRoot root;
  StaticFileHandler handler(root.root(), "/static");
  for (const std::string& bytes : {std::string(), std::string("a\0b\r\n", 5)}) {
    root.WriteFile("blob.bin", bytes);
    const auto response = handler.handle_request(MakeRequest("/static/blob.bin"));
    EXPECT_EQ(response.result(), http::status::ok);
    EXPECT_EQ(response[http::field::content_type], "application/octet-stream");
    EXPECT_EQ(response[http::field::content_length], std::to_string(bytes.size()));
    EXPECT_FALSE(response.keep_alive());
    EXPECT_EQ(response.body(), bytes);
  }
}

TEST(StaticFileHandlerTest, ErrorResponsesHaveConsistentHeadersAndBodies) {
  StaticRoot root;
  StaticFileHandler handler(root.root(), "/static");
  const Response missing = handler.handle_request(MakeRequest("/static/missing.txt"));
  EXPECT_EQ(missing.result(), http::status::not_found);
  EXPECT_EQ(missing[http::field::content_type], "text/plain");
  EXPECT_EQ(missing.body(), "404 Not Found\n");
  EXPECT_EQ(missing[http::field::content_length], "14");
  EXPECT_FALSE(missing.keep_alive());

  const Response invalid = handler.handle_request(MakeRequest("invalid"));
  EXPECT_EQ(invalid.result(), http::status::bad_request);
  EXPECT_TRUE(invalid.body().empty());
  EXPECT_FALSE(invalid.keep_alive());
}

TEST(StaticFileHandlerTest, CoversRemainingMimeTypesAndExtensionBoundaries) {
  const std::pair<const char*, const char*> cases[] = {
      {"PAGE.HTM", "text/html"}, {"style.CSS", "text/css"},
      {"app.JS", "application/javascript"}, {"data.JSON", "application/json"},
      {"image.PNG", "image/png"}, {"image.GIF", "image/gif"},
      {"image.SVG", "image/svg+xml"}, {"image.ICO", "image/x-icon"},
      {"doc.PDF", "application/pdf"}, {"data.XML", "application/xml"},
      {"dir.html/file", "application/octet-stream"},
      {"file.", "application/octet-stream"}};
  StaticRoot root;
  StaticFileHandler handler(root.root(), "/static");
  for (const auto& entry : cases) {
    SCOPED_TRACE(entry.first);
    EXPECT_EQ(StaticFileHandler::MimeTypeForPath(entry.first), entry.second);
    // The directory-extension case tests lookup only.
    if (std::string(entry.first).find('/') != std::string::npos) continue;
    root.WriteFile(entry.first, "contents");
    const auto response = handler.handle_request(
        MakeRequest(std::string("/static/") + entry.first));
    EXPECT_EQ(StatusLine(response), "HTTP/1.1 200 OK");
    EXPECT_NE(Serialize(response).find(std::string("Content-Type: ") + entry.second + "\r\n"),
              std::string::npos);
    EXPECT_EQ(Body(response), "contents");
  }
}

TEST(StaticFileHandlerTest, ServesNestedPathsAndDirectoryIndexes) {
  StaticRoot root;
  root.MakeDirectory("nested");
  root.WriteFile("nested/index.html", "nested home");
  root.WriteFile("nested/hello world.txt", "nested file");
  StaticFileHandler handler(root.root(), "/static");
  EXPECT_EQ(Body(handler.handle_request(MakeRequest("/static/nested/"))),
            "nested home");
  EXPECT_EQ(Body(handler.handle_request(
      MakeRequest("/static//nested/./hello%20world.txt?x=1#fragment"))),
      "nested file");
  EXPECT_EQ(StatusLine(handler.handle_request(MakeRequest("/static/nested"))),
            "HTTP/1.1 404 Not Found");
}

TEST(StaticFileHandlerTest, BlocksMixedAndEncodedTraversalComponents) {
  StaticRoot root;
  root.WriteFile("hello.txt", "public");
  StaticFileHandler handler(root.root(), "/static");
  for (const char* path : {"/static/%2E%2E/hello.txt",
                           "/static/.%2e/hello.txt",
                           "/static/%2e./hello.txt",
                           "/static/nested%2f..%2fhello.txt",
                           "/static/..%2Fhello.txt"}) {
    EXPECT_EQ(StatusLine(handler.handle_request(MakeRequest(path))),
              "HTTP/1.1 404 Not Found") << path;
  }
}

TEST(StaticFileHandlerTest, TemporaryRootRemovesAllCreatedFilesAndDirectories) {
  std::string directory;
  {
    StaticRoot root;
    directory = root.root();
    root.MakeDirectory("nested");
    root.WriteFile("nested/new.jpeg", "bytes");
    root.WriteFile("photo.jpeg", "bytes");
  }
  struct stat info;
  EXPECT_EQ(stat(directory.c_str(), &info), -1);
}

TEST(StaticFileHandlerTest, RootAndEmptyPrefixesServeFullRequestPaths) {
  StaticRoot root;
  root.WriteFile("index.html", "home");
  root.WriteFile("hello.txt", "hello");
  for (const char* prefix : {"", "/"}) {
    StaticFileHandler handler(root.root(), prefix);
    EXPECT_EQ(Body(handler.handle_request(MakeRequest("/"))), "home") << prefix;
    EXPECT_EQ(Body(handler.handle_request(MakeRequest("/hello.txt"))), "hello")
        << prefix;
  }
}

TEST(StaticFileHandlerTest, RejectsNullBytesInsteadOfTruncatingFilePaths) {
  StaticRoot root;
  root.WriteFile("hello.txt", "must not leak");
  StaticFileHandler handler(root.root(), "/static");
  for (const std::string& path : {std::string("/static/hello.txt%00.jpg"),
                                 std::string("/static/hello.txt\0.jpg", 22)}) {
    EXPECT_EQ(StatusLine(handler.handle_request(MakeRequest(path))),
              "HTTP/1.1 404 Not Found");
  }
}

TEST(StaticFileHandlerTest, BlocksSymlinksToFilesAndDirectoriesOutsideRoot) {
  StaticRoot root;
  StaticRoot outside;
  outside.WriteFile("secret.txt", "private");
  root.MakeSymlink("file.txt", outside.root() + "/secret.txt");
  root.MakeSymlink("directory", outside.root());
  StaticFileHandler handler(root.root(), "/static");
  for (const char* path : {"/static/file.txt", "/static/directory/secret.txt"}) {
    const auto response = handler.handle_request(MakeRequest(path));
    EXPECT_EQ(StatusLine(response), "HTTP/1.1 404 Not Found") << path;
    EXPECT_EQ(Serialize(response).find("private"), std::string::npos);
  }
}

TEST(StaticFileHandlerTest, AllowsSymlinksWithinRootAndSymlinkedRoot) {
  StaticRoot root;
  StaticRoot aliases;
  root.WriteFile("hello.txt", "public");
  root.MakeSymlink("alias.txt", "hello.txt");
  aliases.MakeSymlink("root", root.root());
  StaticFileHandler handler(aliases.root() + "/root", "/static");
  EXPECT_EQ(Body(handler.handle_request(MakeRequest("/static/alias.txt"))),
            "public");
}

TEST(StaticFileHandlerTest, RejectsSiblingDirectorySharingRootName) {
  StaticRoot parent;
  parent.MakeDirectory("public");
  parent.MakeDirectory("public-other");
  parent.WriteFile("public-other/secret.txt", "private");
  parent.MakeSymlink("public/link", "../public-other");
  StaticFileHandler handler(parent.root() + "/public", "/static");
  EXPECT_EQ(StatusLine(handler.handle_request(MakeRequest("/static/link/secret.txt"))),
            "HTTP/1.1 404 Not Found");
}

TEST(StaticFileHandlerTest, PreservesLiteralInvalidEscapesAndDecodesOnlyOnce) {
  StaticRoot root;
  StaticFileHandler handler(root.root(), "/static");
  for (const char* name : {"a%", "a%2", "a%GG", "%2e%2e"}) {
    root.WriteFile(name, "literal");
  }
  for (const char* path : {"/static/a%", "/static/a%2", "/static/a%GG",
                           "/static/%252e%252e"}) {
    EXPECT_EQ(Body(handler.handle_request(MakeRequest(path))), "literal") << path;
  }
}
