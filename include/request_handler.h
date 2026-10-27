#ifndef REQUEST_HANDLER_H
#define REQUEST_HANDLER_H

#include <string>

// Generates an HTTP response from a complete request.
class RequestHandler {
 public:
  virtual ~RequestHandler() = default;

  virtual std::string HandleRequest(
      const std::string& request) = 0;
};

#endif