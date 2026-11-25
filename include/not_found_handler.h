#ifndef NOT_FOUND_HANDLER_H
#define NOT_FOUND_HANDLER_H

#include "request_handler.h"

// Answers every request with a plain-text 404 Not Found response.
//
// Configured at "/" so it handles any request that no other location
// matches. Takes no configuration and keeps no per-request state.
class NotFoundHandler : public RequestHandler {
 public:
  Response handle_request(const Request& request) override;

  std::string HandlerName(const Request&) const override {
    return "NotFoundHandler";
  }
};

#endif
