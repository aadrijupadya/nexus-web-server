#include "proxy_http_headers.h"

#include <string>
#include <vector>

void RemoveHopByHopHeaders(http::fields& headers) {
  std::vector<std::string> named;
  const auto connection = headers.equal_range(http::field::connection);
  for (auto it = connection.first; it != connection.second; ++it) {
    auto value = it->value();
    while (!value.empty()) {
      const auto comma = value.find(',');
      auto token = value.substr(0, comma);
      const auto first = token.find_first_not_of(" \t");
      if (first != boost::beast::string_view::npos) {
        const auto last = token.find_last_not_of(" \t");
        named.emplace_back(token.substr(first, last - first + 1));
      }
      if (comma == boost::beast::string_view::npos) break;
      value.remove_prefix(comma + 1);
    }
  }
  for (const auto& name : named) headers.erase(name);
  for (const auto* name : {"Connection", "Proxy-Connection", "Keep-Alive",
                           "Proxy-Authenticate", "Proxy-Authorization", "TE",
                           "Trailer", "Transfer-Encoding", "Upgrade"}) {
    headers.erase(name);
  }
}
