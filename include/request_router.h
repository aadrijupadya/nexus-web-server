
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

  Response handle_request(const Request& request) override;

  bool RedactQueryInLogs(const Request& request) const override;

  // Name of the handler the request routes to, or "None" when the
  // target is invalid or no route matches.
  std::string HandlerName(const Request& request) const override;

 private:
  // Longest-prefix match for the request target. Returns nullptr when
  // the target does not start with '/' or no route matches.
  std::shared_ptr<RequestHandler> SelectHandler(
      const Request& request) const;

  struct Route {
    std::string path;
    std::shared_ptr<RequestHandler> handler;
  };

  std::vector<Route> routes_;
};

#endif
