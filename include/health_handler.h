#ifndef HEALTH_HANDLER_H
#define HEALTH_HANDLER_H

#include "request_handler.h"

// Answers every request with 200 OK and the plain-text body "OK".
//
// Configured at /health so uptime checks and load balancers can tell the
// server is up. Takes no configuration and keeps no per-request state.
class HealthHandler : public RequestHandler {
 public:
  Response handle_request(const Request& request) override;

  std::string HandlerName(const Request&) const override {
    return "HealthHandler";
  }
};

#endif
