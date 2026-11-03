#include "request_router.h"

#include <sstream>
#include <stdexcept>

void RequestRouter::AddRoute(
    const std::string& path,
    std::shared_ptr<RequestHandler> handler)
{
    if (!handler) {
        throw std::invalid_argument("RequestRouter::AddRoute: null handler");
    }

    // "/static/" and "/static" are the same route; keep "/" intact.
    std::string normalized = path;
    while (normalized.size() > 1 && normalized.back() == '/') {
        normalized.pop_back();
    }

    routes_.push_back({normalized, handler});
}

std::string RequestRouter::HandleRequest(const std::string& request)
{
    std::istringstream stream(request);
    std::string method, path, version;

    if (!(stream >> method >> path >> version) ||
        path.empty() || path[0] != '/') {
        return "HTTP/1.1 400 Bad Request\r\n"
               "Content-Length: 0\r\n"
               "Connection: close\r\n\r\n";
    }

    // The query string and fragment are not part of the path, so they must
    // not affect matching. Handlers still receive the full original request.
    path = path.substr(0, path.find_first_of("?#"));

    std::shared_ptr<RequestHandler> selected;
    size_t longest = 0;

    for (const auto& route : routes_) {
        const std::string& prefix = route.path;

        bool matches = path.compare(0, prefix.size(), prefix) == 0 &&
            (prefix == "/" ||
             path.size() == prefix.size() ||
             path[prefix.size()] == '/');

        if (matches && (!selected || prefix.size() > longest)) {
            selected = route.handler;
            longest = prefix.size();
        }
    }

    if (!selected) {
        return "HTTP/1.1 404 Not Found\r\n"
               "Content-Length: 0\r\n"
               "Connection: close\r\n\r\n";
    }

    return selected->HandleRequest(request);
}