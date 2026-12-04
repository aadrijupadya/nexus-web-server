#include "caching_proxy_config.h"

#include <boost/asio/ip/address.hpp>

#include <limits>
#include <map>
#include <stdexcept>

namespace {

bool IsHost(const std::string& host) {
  boost::system::error_code error;
  boost::asio::ip::make_address(host, error);
  if (!error) return host.find('%') == std::string::npos;
  if (host.empty() || host.size() > 253) return false;
  const std::size_t end = host.back() == '.' ? host.size() - 1 : host.size();
  if (end == 0) return false;
  for (std::size_t begin = 0; begin < end;) {
    const auto dot = host.find('.', begin);
    const std::size_t stop = dot == std::string::npos ? end : dot;
    if (stop == begin || stop - begin > 63 || host[begin] == '-' ||
        host[stop - 1] == '-') {
      return false;
    }
    for (std::size_t i = begin; i < stop; ++i) {
      const char c = host[i];
      if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-')) {
        return false;
      }
    }
    begin = stop + 1;
    if (begin == end) return false;  // Two trailing dots.
  }
  return true;
}

}  // namespace

CachingProxyConfig ParseCachingProxyConfig(const NginxConfig& config,
                                           const std::string& location) {
  std::map<std::string, std::string> options{
      {"upstream_host", ""}, {"upstream_port", ""},
      {"upstream_timeout_ms", ""}, {"max_response_bytes", ""},
      {"max_inflight", ""}, {"cache_max_bytes", ""},
      {"cache_max_entries", ""}, {"cache_max_object_bytes", ""}};
  auto invalid = [&](const std::string& option) {
    return std::runtime_error("invalid caching_proxy option " + option +
                              " at " + location);
  };

  for (const auto& statement : config.statements_) {
    const auto& tokens = statement->tokens_;
    if (tokens.empty() || tokens[0] == "handler") continue;
    auto option = options.find(tokens[0]);
    if (option == options.end() || tokens.size() != 2 ||
        statement->child_block_ || !option->second.empty() ||
        tokens[1].empty()) {
      throw invalid(tokens[0]);
    }
    option->second = tokens[1];
  }

  auto number = [&](const std::string& name, std::size_t min,
                    std::size_t max = std::numeric_limits<std::size_t>::max()) {
    const auto& text = options.at(name);
    std::size_t result = 0;
    for (char c : text) {
      if (c < '0' || c > '9') throw invalid(name);
      const unsigned digit = c - '0';
      if (result > max / 10 || (result == max / 10 && digit > max % 10)) {
        throw invalid(name);
      }
      result = result * 10 + digit;
    }
    if (text.empty() || result < min) throw invalid(name);
    return result;
  };

  const auto& host = options.at("upstream_host");
  if (!IsHost(host)) throw invalid("upstream_host");
  CachingProxyConfig parsed{
      host, static_cast<unsigned>(number("upstream_port", 1, 65535)),
      std::chrono::milliseconds(number("upstream_timeout_ms", 1, 2147483647)),
      number("max_response_bytes", 1), number("max_inflight", 1),
      number("cache_max_bytes", 0), number("cache_max_entries", 1),
      number("cache_max_object_bytes", 1)};
  if (parsed.cache_max_object_bytes > parsed.max_response_bytes ||
      (parsed.cache_max_bytes != 0 &&
       parsed.cache_max_object_bytes > parsed.cache_max_bytes)) {
    throw invalid("cache_max_object_bytes");
  }
  return parsed;
}
