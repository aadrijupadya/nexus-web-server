
#include "static_file_handler.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <memory>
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

// Decode percent-encoded characters so encoded traversal attempts
// are caught by the same checks as ordinary ".." components.
std::string UrlDecode(const std::string& text) {
  std::string decoded;
  decoded.reserve(text.size());

  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size() &&
        IsHexDigit(text[i + 1]) && IsHexDigit(text[i + 2])) {
      decoded.push_back(
          static_cast<char>(HexValue(text[i + 1]) * 16 +
                            HexValue(text[i + 2])));
      i += 2;
    } else {
      decoded.push_back(text[i]);
    }
  }

  return decoded;
}

// Split a path into components, rejecting parent-directory traversal.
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

// Strip the configured URL prefix before resolving the filesystem path.
//
// Routing contract: the router matches literal prefixes, so a request
// for a partial-segment match such as /static2/index.html can be
// routed to the handler configured at /static. This handler only
// serves a target when the configured prefix matches exactly or as a
// full path segment ("/static" or "/static/..."). A partial-segment
// match intentionally returns 404 here: it keeps the existing path
// containment behavior, avoids serving a file from an unexpected path
// (for example ./www/2/index.html), and leaves an unconfigured route
// such as /static2 as a 404.
bool StripPrefix(const std::string& target, const std::string& prefix,
                 std::string* relative) {
  if (prefix.empty() || prefix == "/") {
    *relative = target;
  } else if (target == prefix) {
    *relative = "/";
  } else if (target.compare(0, prefix.size() + 1, prefix + "/") == 0) {
    *relative = target.substr(prefix.size());
  } else {
    return false;
  }

  return true;
}

std::string JoinPath(const std::string& directory,
                     const std::string& name) {
  if (directory.empty()) {
    return name;
  }

  return directory + (directory.back() == '/' ? "" : "/") + name;
}

bool CanonicalPath(const std::string& path, std::string* resolved) {
  std::unique_ptr<char, decltype(&std::free)> canonical(
      realpath(path.c_str(), nullptr), &std::free);

  if (!canonical) {
    return false;
  }

  *resolved = canonical.get();
  return true;
}

// Resolve symlinks and ensure the resolved file stays inside the root.
// The served filesystem must not be concurrently modified by untrusted users.
bool ResolveFilePath(const std::string& root,
                     const std::string& relative,
                     std::string* file_path,
                     std::string* resolved_path) {
  // POSIX path APIs terminate at NUL.
  if (relative.find('\0') != std::string::npos) {
    return false;
  }

  std::vector<std::string> components;
  if (!SplitPathComponents(relative, &components)) {
    return false;
  }

  if (components.empty() || relative.back() == '/') {
    components.push_back("index.html");
  }

  *file_path = root;
  for (const auto& component : components) {
    *file_path = JoinPath(*file_path, component);
  }

  std::string resolved_root;
  if (!CanonicalPath(root.empty() ? "." : root, &resolved_root) ||
      !CanonicalPath(*file_path, resolved_path)) {
    return false;
  }

  const std::string root_prefix = JoinPath(resolved_root, "");

  return resolved_path->compare(
      0, root_prefix.size(), root_prefix) == 0;
}

bool IsRegularFile(const std::string& path) {
  struct stat info;

  if (stat(path.c_str(), &info) != 0) {
    return false;
  }

  return S_ISREG(info.st_mode);
}

// Construct a structured HTTP response.
// Serialization is handled by the session, not by the handler.
Response MakeResponse(http::status status,
                      const std::string& content_type,
                      const std::string& body,
                      unsigned version) {
  Response response{status, version};

  response.set(http::field::content_type, content_type);
  response.keep_alive(false);
  response.body() = body;
  response.prepare_payload();

  return response;
}

Response NotFoundResponse(unsigned version) {
  return MakeResponse(
      http::status::not_found,
      "text/plain",
      "404 Not Found\n",
      version);
}

Response BadRequestResponse(unsigned version) {
  return MakeResponse(
      http::status::bad_request,
      "text/plain",
      "",
      version);
}

}  // namespace

StaticFileHandler::StaticFileHandler(
    const std::string& root_directory,
    const std::string& url_prefix)
    : root_directory_(root_directory),
      url_prefix_(url_prefix) {}

StaticFileHandler::StaticFileHandler(
    const std::string& root_directory)
    : StaticFileHandler(root_directory, "") {}

std::string StaticFileHandler::MimeTypeForPath(
    const std::string& path) {
  const size_t slash = path.find_last_of('/');
  const size_t dot = path.find_last_of('.');

  if (dot == std::string::npos ||
      (slash != std::string::npos && dot < slash)) {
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

Response StaticFileHandler::handle_request(
    const Request& request) {
  // The session has already parsed the HTTP request.
  // No need to parse a raw request line.
  std::string target(request.target());

  if (target.empty() || target[0] != '/') {
    BOOST_LOG_TRIVIAL(warning)
        << "StaticFileHandler: invalid request target, returning 400";

    return BadRequestResponse(request.version());
  }

  // Query strings and fragments are not part of the file path.
  target = target.substr(0, target.find_first_of("?#"));
  target = UrlDecode(target);

  std::string relative;

  if (!StripPrefix(target, url_prefix_, &relative)) {
    BOOST_LOG_TRIVIAL(warning)
        << "StaticFileHandler: request path " << target
        << " is outside prefix " << url_prefix_
        << ", returning 404";

    return NotFoundResponse(request.version());
  }

  std::string file_path;
  std::string resolved_path;

  if (!ResolveFilePath(
          root_directory_, relative, &file_path, &resolved_path) ||
      !IsRegularFile(resolved_path)) {
    BOOST_LOG_TRIVIAL(warning)
        << "StaticFileHandler: missing or unsafe request path, returning 404";

    return NotFoundResponse(request.version());
  }

  // Open the checked canonical path.
  // Use the requested extension for MIME detection.
  std::ifstream file(resolved_path, std::ios::binary);

  if (!file) {
    BOOST_LOG_TRIVIAL(warning)
        << "StaticFileHandler: could not open "
        << file_path << ", returning 404";

    return NotFoundResponse(request.version());
  }

  std::ostringstream contents;
  contents << file.rdbuf();

  if (file.bad()) {
    BOOST_LOG_TRIVIAL(error)
        << "StaticFileHandler: error reading "
        << file_path << ", returning 404";

    return NotFoundResponse(request.version());
  }

  BOOST_LOG_TRIVIAL(info)
      << "StaticFileHandler: served " << file_path;

  return MakeResponse(
      http::status::ok,
      MimeTypeForPath(file_path),
      contents.str(),
      request.version());
}
