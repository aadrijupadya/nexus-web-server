#include "crud_handler.h"

#include <cctype>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <boost/json/src.hpp>
#include <boost/log/trivial.hpp>

namespace {

Response MakeResponse(http::status status, const std::string& body,
                      unsigned version) {
  Response response{status, version};
  response.set(http::field::content_type, "application/json");
  response.keep_alive(false);
  response.body() = body;
  response.prepare_payload();
  return response;
}

Response ErrorResponse(http::status status, const std::string& message,
                       unsigned version) {
  return MakeResponse(status, "{\"error\": \"" + message + "\"}", version);
}

Response MethodNotAllowed(const std::string& allow, unsigned version) {
  Response response = ErrorResponse(http::status::method_not_allowed,
                                     "method not allowed", version);
  response.set(http::field::allow, allow);
  return response;
}

bool ParseId(const std::string& text, CrudStore::Id* id) {
  if (text.empty()) return false;
  CrudStore::Id value = 0;
  for (char c : text) {
    if (c < '0' || c > '9') return false;
    CrudStore::Id digit = c - '0';
    if (value > (std::numeric_limits<CrudStore::Id>::max() - digit) / 10) {
      return false;
    }
    value = value * 10 + digit;
  }
  if (value == 0) return false;
  *id = value;
  return true;
}

bool IsValidJson(const std::string& text) {
  boost::system::error_code ec;
  boost::json::parse(text, ec);
  return !ec;
}

std::string IdJson(CrudStore::Id id) {
  return "{\"id\": " + std::to_string(id) + "}";
}

std::string IdListJson(const std::vector<CrudStore::Id>& ids) {
  std::string json = "[";
  for (std::size_t i = 0; i < ids.size(); ++i) {
    if (i > 0) json += ", ";
    json += std::to_string(ids[i]);
  }
  return json + "]";
}

// Splits "/a/b" into {"a", "b"}. An empty path gives no parts.
std::vector<std::string> SplitPath(const std::string& path) {
  std::vector<std::string> parts;
  std::size_t start = 1;
  while (start <= path.size()) {
    std::size_t end = path.find('/', start);
    if (end == std::string::npos) end = path.size();
    parts.push_back(path.substr(start, end - start));
    start = end + 1;
  }
  return parts;
}

// Decodes %XX escapes. Returns false on a malformed escape.
bool PercentDecode(const std::string& text, std::string* decoded) {
  decoded->clear();
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '%') {
      decoded->push_back(text[i]);
      continue;
    }
    if (i + 2 >= text.size() ||
        !std::isxdigit(static_cast<unsigned char>(text[i + 1])) ||
        !std::isxdigit(static_cast<unsigned char>(text[i + 2]))) {
      return false;
    }
    decoded->push_back(
        static_cast<char>(std::stoi(text.substr(i + 1, 2), nullptr, 16)));
    i += 2;
  }
  return true;
}

}  // namespace

CrudHandler::CrudHandler(std::shared_ptr<CrudStore> store,
                         const std::string& url_prefix)
    : store_(std::move(store)), url_prefix_(url_prefix) {}

Response CrudHandler::handle_request(const Request& request) {
  const unsigned version = request.version();
  std::string target(request.target());
  target = target.substr(0, target.find_first_of("?#"));

  // The router matches literal prefixes, so /api2 can reach /api.
  if (target.compare(0, url_prefix_.size(), url_prefix_) != 0 ||
      (target.size() > url_prefix_.size() &&
       target[url_prefix_.size()] != '/')) {
    return ErrorResponse(http::status::not_found, "not found", version);
  }

  std::vector<std::string> parts =
      SplitPath(target.substr(url_prefix_.size()));
  if (parts.empty() || parts.size() > 2 || parts[0].empty() ||
      (parts.size() == 2 && parts[1].empty())) {
    return ErrorResponse(http::status::bad_request,
                         "expected /<entity> or /<entity>/<id>", version);
  }
  for (std::string& part : parts) {
    std::string decoded;
    if (!PercentDecode(part, &decoded)) {
      return ErrorResponse(http::status::bad_request,
                           "invalid percent-encoding", version);
    }
    part = decoded;
  }
  const std::string& entity = parts[0];
  const std::string& body = request.body();

  try {
    if (parts.size() == 1) {
      switch (request.method()) {
        case http::verb::get:
          return MakeResponse(http::status::ok,
                              IdListJson(store_->List(entity)), version);
        case http::verb::post:
          if (!IsValidJson(body)) {
            return ErrorResponse(http::status::bad_request,
                                 "body is not valid JSON", version);
          }
          return MakeResponse(http::status::created,
                              IdJson(store_->Create(entity, body)), version);
        default:
          return MethodNotAllowed("GET, POST", version);
      }
    }

    CrudStore::Id id = 0;
    if (!ParseId(parts[1], &id)) {
      return ErrorResponse(http::status::bad_request,
                           "id must be a positive integer", version);
    }

    switch (request.method()) {
      case http::verb::get: {
        boost::optional<std::string> data = store_->Read(entity, id);
        if (!data) {
          return ErrorResponse(http::status::not_found, "not found", version);
        }
        return MakeResponse(http::status::ok, *data, version);
      }
      case http::verb::put: {
        if (!IsValidJson(body)) {
          return ErrorResponse(http::status::bad_request,
                               "body is not valid JSON", version);
        }
        CrudStore::PutResult result = store_->Put(entity, id, body);
        return MakeResponse(result == CrudStore::PutResult::kCreated
                                ? http::status::created
                                : http::status::ok,
                            IdJson(id), version);
      }
      case http::verb::delete_:
        if (!store_->Delete(entity, id)) {
          return ErrorResponse(http::status::not_found, "not found", version);
        }
        return MakeResponse(http::status::no_content, "", version);
      default:
        return MethodNotAllowed("GET, PUT, DELETE", version);
    }
  } catch (const std::invalid_argument&) {
    return ErrorResponse(http::status::bad_request, "invalid entity name",
                         version);
  } catch (const std::exception& e) {
    BOOST_LOG_TRIVIAL(error) << "CrudHandler: " << e.what();
    return ErrorResponse(http::status::internal_server_error, "storage error",
                         version);
  }
}
