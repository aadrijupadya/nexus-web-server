#ifndef ECHO_HANDLER_H
#define ECHO_HANDLER_H

#include "request_handler.h"

// Returns a 200 OK response containing the serialized HTTP request.
class EchoHandler : public RequestHandler {
 public:
  Response handle_request(const Request& request) override;

  std::string HandlerName(const Request&) const override {
    return "EchoHandler";
  }
};

#endif
