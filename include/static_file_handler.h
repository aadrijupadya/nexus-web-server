#ifndef STATIC_FILE_HANDLER_H
#define STATIC_FILE_HANDLER_H

#include "request_handler.h"

#include <string>

// Serves static files from a configured base directory.
//
// The handler is bound to the URL prefix it is routed under (for example
// "/static") and a root directory on disk (for example "./www"). A request
// for "<prefix>/somefile.html" is served the file "<root>/somefile.html".
// The RequestRouter passes the parsed request to handle_request(), so
// the prefix is needed to strip it from the request target.
//
// Requests for missing or unreadable files, and requests that try to escape
// the root directory with ".." or symlinks, get a 404 response. The served
// filesystem must not be concurrently modified by untrusted users.
class StaticFileHandler : public RequestHandler {
 public:
  // Serves files under root_directory for request paths under url_prefix.
  // An empty url_prefix or "/" serves the full request path relative to the root.
  StaticFileHandler(const std::string& root_directory,
                    const std::string& url_prefix);

  // Convenience constructor with no URL prefix: the whole request path is
  // interpreted relative to root_directory.
  explicit StaticFileHandler(const std::string& root_directory);

  Response handle_request(const Request& request) override;

  std::string HandlerName(const Request&) const override {
    return "StaticFileHandler";
  }
  // Returns the value for the Content-Type header based on the extension
  // of the given path, e.g. ".html" -> "text/html". Unknown extensions
  // return "application/octet-stream". Exposed so it can be unit tested
  // without touching the filesystem.
  static std::string MimeTypeForPath(const std::string& path);

  const std::string& root_directory() const { return root_directory_; }
  const std::string& url_prefix() const { return url_prefix_; }

 private:
  std::string root_directory_;
  std::string url_prefix_;
};

#endif
