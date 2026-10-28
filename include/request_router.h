#ifndef REQUEST_ROUTER_H
#define REQUEST_ROUTER_H

#include "request_handler.h"

#include <memory>
#include <string>
#include <vector>

class RequestRouter : public RequestHandler {
public:
    void AddRoute(const std::string& path,
                  std::shared_ptr<RequestHandler> handler);

    std::string HandleRequest(const std::string& request) override;

private:
    struct Route {
        std::string path;
        std::shared_ptr<RequestHandler> handler;
    };

    std::vector<Route> routes_;
};

#endif