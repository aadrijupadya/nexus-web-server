#include "static_file_handler.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <boost/log/trivial.hpp>

namespace {

std::string ToLower(const std::string& text) {
  std::string lowered = text;
  std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return lowered;
}

bool IsHexDigit(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
         (c >= 'A' && c <= 'F');
}

int HexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return c - 'A' + 10;
}

// Decodes %XX escapes so that encoded traversal attempts such as
// "/static/%2e%2e/secret" are caught by the same ".." check as plain ones.
// A '%' that is not followed by two hex digits is left as-is.
std::string UrlDecode(const std::string& text) {
  std::string decoded;
  decoded.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size() && IsHexDigit(text[i + 1]) &&
        IsHexDigit(text[i + 2])) {
      decoded.push_back(
          static_cast<char>(HexValue(text[i + 1]) * 16 + HexValue(text[i + 2])));
      i += 2;
    } else {
      decoded.push_back(text[i]);
    }
  }
  return decoded;
}

// Splits a path on '/', dropping empty components and "." components.
// Returns false if any component is "..": callers treat that as an attempt
// to escape the served root directory.
bool SplitPathComponents(const std::string& path,
                         std::vector<std::string>* components) {
  std::string current;
  for (size_t i = 0; i <= path.size(); ++i) {
    if (i == path.size() || path[i] == '/') {
      if (current == "..") {
        return false;
      }
      if (!current.empty() && current != ".") {
        components->push_back(current);
      }
      current.clear();
    } else {
      current.push_back(path[i]);
    }
  }
  return true;
}

bool IsRegularFile(const std::string& path) {
  struct stat info;
  if (stat(path.c_str(), &info) != 0) {
    return false;
  }
  return S_ISREG(info.st_mode);
}

std::string MakeResponse(const std::string& status,
                         const std::string& content_type,
                         const std::string& body) {
  return "HTTP/1.1 " + status + "\r\n" +
         "Content-Type: " + content_type + "\r\n" +
         "Content-Length: " + std::to_string(body.size()) + "\r\n" +
         "Connection: close\r\n\r\n" + body;
}

std::string NotFoundResponse() {
  return MakeResponse("404 Not Found", "text/plain", "404 Not Found\n");
}

std::string BadRequestResponse() {
  return "HTTP/1.1 400 Bad Request\r\n"
         "Content-Length: 0\r\n"
         "Connection: close\r\n\r\n";
}

}  // namespace

StaticFileHandler::StaticFileHandler(const std::string& root_directory,
                                     const std::string& url_prefix)
    : root_directory_(root_directory), url_prefix_(url_prefix) {}

StaticFileHandler::StaticFileHandler(const std::string& root_directory)
    : StaticFileHandler(root_directory, "") {}

std::string StaticFileHandler::MimeTypeForPath(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  const size_t dot = path.find_last_of('.');
  if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
    return "application/octet-stream";
  }

  const std::string extension = ToLower(path.substr(dot));
  if (extension == ".html" || extension == ".htm") return "text/html";
  if (extension == ".txt") return "text/plain";
  if (extension == ".css") return "text/css";
  if (extension == ".js") return "application/javascript";
  if (extension == ".json") return "application/json";
  if (extension == ".jpg" || extension == ".jpeg") return "image/jpeg";
  if (extension == ".png") return "image/png";
  if (extension == ".gif") return "image/gif";
  if (extension == ".svg") return "image/svg+xml";
  if (extension == ".ico") return "image/x-icon";
  if (extension == ".pdf") return "application/pdf";
  if (extension == ".zip") return "application/zip";
  if (extension == ".xml") return "application/xml";
  return "application/octet-stream";
}

std::string StaticFileHandler::HandleRequest(const std::string& request) {
  std::istringstream stream(request);
  std::string method, target, version;
  if (!(stream >> method >> target >> version) || target.empty() ||
      target[0] != '/') {
    BOOST_LOG_TRIVIAL(warning)
        << "StaticFileHandler: malformed request, returning 400";
    return BadRequestResponse();
  }

  // Query strings and fragments are not part of the file path.
  target = target.substr(0, target.find_first_of("?#"));
  target = UrlDecode(target);

  // Strip the URL prefix this handler is routed under, leaving the path
  // relative to the root directory. A request that does not start with the
  // prefix cannot be mapped into the root, so it is a 404.
  std::string relative;
  if (url_prefix_.empty()) {
    relative = target;
  } else if (target == url_prefix_) {
    relative = "/";
  } else if (target.compare(0, url_prefix_.size() + 1,
                            url_prefix_ + "/") == 0) {
    relative = target.substr(url_prefix_.size());
  } else {
    BOOST_LOG_TRIVIAL(warning) << "StaticFileHandler: request path " << target
                               << " is outside prefix " << url_prefix_
                               << ", returning 404";
    return NotFoundResponse();
  }

  // Resolve the relative path component by component, rejecting any ".."
  // so a request can never escape the configured root directory.
  std::vector<std::string> components;
  if (!SplitPathComponents(relative, &components)) {
    BOOST_LOG_TRIVIAL(warning) << "StaticFileHandler: blocked path traversal "
                                  "attempt in request path "
                               << target;
    return NotFoundResponse();
  }

  // A request for the prefix itself (or a directory under it) serves that
  // directory's index.html when one exists.
  if (components.empty() || relative.back() == '/') {
    components.push_back("index.html");
  }

  std::string file_path = root_directory_;
  for (const std::string& component : components) {
    if (!file_path.empty() && file_path.back() != '/') {
      file_path += "/";
    }
    file_path += component;
  }

  if (!IsRegularFile(file_path)) {
    BOOST_LOG_TRIVIAL(warning) << "StaticFileHandler: no such file "
                               << file_path << ", returning 404";
    return NotFoundResponse();
  }

  std::ifstream file(file_path, std::ios::binary);
  if (!file) {
    BOOST_LOG_TRIVIAL(warning) << "StaticFileHandler: could not open "
                               << file_path << ", returning 404";
    return NotFoundResponse();
  }
  std::ostringstream contents;
  contents << file.rdbuf();
  if (file.bad()) {
    BOOST_LOG_TRIVIAL(error) << "StaticFileHandler: error reading "
                             << file_path << ", returning 404";
    return NotFoundResponse();
  }

  BOOST_LOG_TRIVIAL(info) << "StaticFileHandler: served " << file_path;
  return MakeResponse("200 OK", MimeTypeForPath(file_path), contents.str());
}
