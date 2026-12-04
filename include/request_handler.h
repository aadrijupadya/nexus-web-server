#ifndef REQUEST_HANDLER_H
#define REQUEST_HANDLER_H

#include "http_types.h"

#include <string>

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

  // The router passes the path without its query or fragment.
  virtual bool MatchesPath(const std::string& path,
                           const std::string& prefix) const {
    return path.compare(0, prefix.size(), prefix) == 0;
  }

  // Whether request logs should omit the query and fragment.
  virtual bool RedactQueryInLogs(const Request& /*request*/) const {
    return false;
  }

  // Name of the handler that serves this request, reported in the
  // [ResponseMetrics] log line. Concrete handlers return their own name;
  // the router returns the name of the handler the request routes to.
  virtual std::string HandlerName(const Request& /*request*/) const {
    return "Unknown";
  }
};

#endif
