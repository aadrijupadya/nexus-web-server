#ifndef REQUEST_HANDLER_H
#define REQUEST_HANDLER_H

#include "http_types.h"

// Base interface for long-lived request handlers.
//
// A handler is constructed once for a configured location and can serve
// multiple requests. Implementations must keep request-specific state local
// to handle_request().
class RequestHandler {
 public:
  virtual ~RequestHandler() = default;

  // Accepts a parsed HTTP request and returns a structured HTTP response.
  // The server core is responsible for serializing the response.
  virtual Response handle_request(const Request& request) = 0;
};

#endif
