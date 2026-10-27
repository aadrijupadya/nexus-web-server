#ifndef ECHO_HANDLER_H
#define ECHO_HANDLER_H

#include "request_handler.h"

class EchoHandler : public RequestHandler {
 public:
  std::string HandleRequest(
      const std::string& request) override;
};

#endif