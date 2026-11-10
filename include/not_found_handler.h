#ifndef NOT_FOUND_HANDLER_H
#define NOT_FOUND_HANDLER_H

#include "request_handler.h"

// Answers every request with a plain-text 404 Not Found response.
//
// NOTE: Daniel Tritasavit owns the 404 handler for Assignment 6. This is
// a minimal version so the handler factory can create "not_found"
// handlers now; he can take it over or refine the response as needed.
class NotFoundHandler : public RequestHandler {
 public:
  Response handle_request(const Request& request) override;
};

#endif
