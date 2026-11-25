
#include "request_router.h"

#include <stdexcept>
#include <string>
#include <utility>

void RequestRouter::AddRoute(
    const std::string& path,
    std::shared_ptr<RequestHandler> handler) {
  if (!handler) {
    throw std::invalid_argument("RequestRouter::AddRoute: null handler");
  }

  // Normalize trailing slashes, preserving the root route.
  std::string normalized = path;
  while (normalized.size() > 1 && normalized.back() == '/') {
    normalized.pop_back();
  }

  routes_.push_back({normalized, std::move(handler)});
}

std::shared_ptr<RequestHandler> RequestRouter::SelectHandler(
    const Request& request) const {
  std::string path(request.target());

  if (path.empty() || path[0] != '/') {
    return nullptr;
  }

  // Ignore query strings and fragments for route matching.
  path = path.substr(0, path.find_first_of("?#"));

  std::shared_ptr<RequestHandler> selected;
  std::size_t longest = 0;

  for (const auto& route : routes_) {
    const std::string& prefix = route.path;

    // Routing uses literal longest-prefix matching, per the
    // Assignment 6 team plan: a configured prefix matches any
    // request path that starts with it, so /echo matches /echo2.
    // There is no segment-boundary rule. The query string and
    // fragment were already stripped above and never affect
    // matching; handlers still receive the full original request.
    const bool matches = path.compare(0, prefix.size(), prefix) == 0;

    if (matches && (!selected || prefix.size() > longest)) {
      selected = route.handler;
      longest = prefix.size();
    }
  }

  return selected;
}

Response RequestRouter::handle_request(const Request& request) {
  const std::string target(request.target());

  if (target.empty() || target[0] != '/') {
    Response response{http::status::bad_request, request.version()};
    response.keep_alive(false);
    response.prepare_payload();
    return response;
  }

  std::shared_ptr<RequestHandler> selected = SelectHandler(request);

  if (!selected) {
    Response response{http::status::not_found, request.version()};
    response.keep_alive(false);
    response.prepare_payload();
    return response;
  }

  return selected->handle_request(request);
}

std::string RequestRouter::HandlerName(const Request& request) const {
  std::shared_ptr<RequestHandler> selected = SelectHandler(request);
  return selected ? selected->HandlerName(request) : "None";
}
