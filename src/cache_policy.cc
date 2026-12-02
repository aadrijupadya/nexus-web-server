#include "cache_policy.h"

#include <cctype>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace {

using Directives = std::unordered_map<std::string, std::string>;

struct ParsedCacheControl {
  Directives directives;
  bool valid = true;
};

constexpr int64_t kMaxDeltaSeconds = 2147483647;

std::string Trim(const std::string& value) {
  const auto first = value.find_first_not_of(" \t");
  if (first == std::string::npos) return "";

  const auto last = value.find_last_not_of(" \t");
  return value.substr(first, last - first + 1);
}

std::string Lowercase(std::string value) {
  for (char& c : value) {
    c = static_cast<char>(
        std::tolower(static_cast<unsigned char>(c)));
  }
  return value;
}

bool IsToken(const std::string& value) {
  if (value.empty()) return false;

  const std::string punctuation = "!#$%&'*+-.^_`|~";

  for (unsigned char c : value) {
    if (!((c >= 'a' && c <= 'z') ||
          (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9')) &&
        punctuation.find(c) == std::string::npos) {
      return false;
    }
  }
  return true;
}

// Parse a nonnegative integer without overflow or exceptions.
bool ParseDeltaSeconds(const std::string& value,
                       std::chrono::seconds& result) {
  if (value.empty()) return false;

  int64_t seconds = 0;

  for (char c : value) {
    if (c < '0' || c > '9') return false;

    const int digit = c - '0';

    if (seconds > (kMaxDeltaSeconds - digit) / 10) {
      return false;
    }

    seconds = seconds * 10 + digit;
  }

  result = std::chrono::seconds(seconds);
  return true;
}

void AddDirective(const std::string& raw,
                  ParsedCacheControl& parsed) {
  const std::string directive = Trim(raw);
  if (directive.empty()) return;

  const auto equals = directive.find('=');

  const std::string name =
      Lowercase(Trim(directive.substr(0, equals)));

  std::string value;

  if (!IsToken(name)) {
    parsed.valid = false;
    return;
  }

  if (equals != std::string::npos) {
    value = Trim(directive.substr(equals + 1));

    if (value.size() >= 2 &&
        value.front() == '"' && value.back() == '"') {
      value = value.substr(1, value.size() - 2);
    } else if (!IsToken(value)) {
      parsed.valid = false;
    }
  }

  // Duplicate directives are treated as ambiguous.
  if (!parsed.directives.emplace(name, value).second) {
    parsed.valid = false;
  }
}

// Read every Cache-Control header, preserving commas inside quotes.
ParsedCacheControl ParseCacheControl(
    const http::fields& fields) {
  ParsedCacheControl parsed;

  for (const auto& field : fields) {
    if (field.name() != http::field::cache_control) {
      continue;
    }

    const std::string value(
        field.value().data(), field.value().size());

    bool quoted = false;
    bool escaped = false;
    size_t start = 0;

    for (size_t i = 0; i < value.size(); ++i) {
      const char c = value[i];

      if (escaped) {
        escaped = false;
        continue;
      }

      if (quoted && c == '\\') {
        escaped = true;
        continue;
      }

      if (c == '"') {
        quoted = !quoted;
      } else if (c == ',' && !quoted) {
        AddDirective(value.substr(start, i - start), parsed);
        start = i + 1;
      }
    }

    if (quoted || escaped) {
      parsed.valid = false;
    }

    AddDirective(value.substr(start), parsed);
  }

  return parsed;
}

bool HasDirective(const Directives& directives,
                  const std::string& name) {
  return directives.count(name) != 0;
}

bool HasConditionalHeaders(const Request& request) {
  return request.count(http::field::if_match) ||
         request.count(http::field::if_none_match) ||
         request.count(http::field::if_modified_since) ||
         request.count(http::field::if_unmodified_since) ||
         request.count(http::field::if_range);
}

}  // namespace

RequestCacheDecision CachePolicy::EvaluateRequest(
    const Request& request) {
  RequestCacheDecision decision{true, true, true, false};

  // Credentials are outside the supported public-cache scope.
  if (request.count(http::field::authorization) ||
      request.count(http::field::cookie)) {
    return {false, false, false, true};
  }

  if (request.method() != http::verb::get ||
      request.count(http::field::range) ||
      HasConditionalHeaders(request) ||
      !request.body().empty()) {
    decision.allow_lookup = false;
    decision.allow_store = false;
  }

  const auto parsed = ParseCacheControl(request.base());
  const auto& directives = parsed.directives;

  if (HasDirective(directives, "only-if-cached")) {
    decision.allow_upstream = false;
    decision.allow_store = false;
  }

  if (!parsed.valid ||
      HasDirective(directives, "no-store")) {
    decision.allow_lookup = false;
    decision.allow_store = false;
  }

  if (HasDirective(directives, "no-cache")) {
    decision.allow_lookup = false;
  }

  const auto max_age = directives.find("max-age");

  if (max_age != directives.end()) {
    std::chrono::seconds age{0};

    if (!ParseDeltaSeconds(max_age->second, age)) {
      decision.allow_lookup = false;
      decision.allow_store = false;
    } else {
      // Request-specific age limits are not supported yet.
      // Fetching a fresh response is the conservative choice.
      decision.allow_lookup = false;
    }
  }

  // Unsupported request directives conservatively bypass caching.
  for (const auto& directive : directives) {
    const auto& name = directive.first;

    if (name != "no-cache" &&
        name != "no-store" &&
        name != "max-age" &&
        name != "only-if-cached") {
      decision.allow_lookup = false;
      decision.allow_store = false;
    }
  }

  // Conservatively bypass legacy Pragma requests.
  if (request.count(http::field::pragma)) {
    decision.allow_lookup = false;
  }

  return decision;
}

ResponseCacheDecision CachePolicy::EvaluateResponse(
    const Response& response) {
  const ResponseCacheDecision uncacheable{
      false, std::chrono::seconds(0)};

  if (response.result() != http::status::ok ||
      response.count(http::field::set_cookie) ||
      response.count(http::field::vary) ||
      response.count(http::field::content_range)) {
    return uncacheable;
  }

  const auto parsed = ParseCacheControl(response.base());
  const auto& directives = parsed.directives;

  if (!parsed.valid ||
      HasDirective(directives, "no-store") ||
      HasDirective(directives, "private") ||
      HasDirective(directives, "no-cache")) {
    return uncacheable;
  }

  // Only support directives whose semantics we understand.
  for (const auto& directive : directives) {
    const auto& name = directive.first;

    if (name != "public" &&
        name != "max-age" &&
        name != "s-maxage" &&
        name != "must-revalidate" &&
        name != "proxy-revalidate") {
      return uncacheable;
    }
  }

  // Shared-cache freshness takes precedence over max-age.
  auto lifetime = directives.find("s-maxage");

  if (lifetime == directives.end()) {
    lifetime = directives.find("max-age");
  }

  if (lifetime == directives.end()) {
    return uncacheable;
  }

  std::chrono::seconds ttl{0};

  if (!ParseDeltaSeconds(lifetime->second, ttl) ||
      ttl.count() == 0) {
    return uncacheable;
  }

  return {true, ttl};
}
