#include "request_router.h"

#include <sstream>

void RequestRouter::AddRoute(
    const std::string& path,
    std::shared_ptr<RequestHandler> handler)
{
    routes_.push_back({path, handler});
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