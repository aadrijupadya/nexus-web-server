#include "caching_proxy_handler.h"

#include <utility>

namespace {

std::string NormalizePrefix(std::string prefix) {
  while (prefix.size() > 1 && prefix.back() == '/') {
    prefix.pop_back();
  }
  return prefix;
}

}  // namespace

CachingProxyHandler::CachingProxyHandler(std::string prefix, Forward forward)
    : prefix_(NormalizePrefix(std::move(prefix))),
      forward_(std::move(forward)) {}

bool CachingProxyHandler::MatchesPath(const std::string& path,
                                     const std::string& prefix) const {
  return RequestHandler::MatchesPath(path, prefix) &&
         (prefix == "/" || path.size() == prefix.size() ||
          path[prefix.size()] == '/');
}

Response CachingProxyHandler::handle_request(const Request& request) {
  if (request.method() != http::verb::get) {
    Response response{http::status::method_not_allowed, request.version()};
    response.set(http::field::allow, "GET");
    return response;
  }

  const std::string target(request.target());
  const auto query = target.find('?');
  if (target.empty() || target.front() != '/' ||
      target.find('#') != std::string::npos || !request.body().empty()) {
    return Response{http::status::bad_request, request.version()};
  }
  if (!MatchesPath(target.substr(0, query), prefix_)) {
    return Response{http::status::not_found, request.version()};
  }

  std::string origin_target = prefix_ == "/" ? target : target.substr(prefix_.size());
  if (origin_target.empty() || origin_target.front() == '?') {
    origin_target.insert(0, "/");
  }
  Request upstream_request = request;
  upstream_request.target(origin_target);
  return forward_(upstream_request);
}
