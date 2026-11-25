#include "health_handler.h"

// Body is exactly "OK" (2 bytes); prepare_payload sets the matching
// Content-Length.
Response HealthHandler::handle_request(const Request& request) {
  Response response{http::status::ok, request.version()};

  response.set(http::field::content_type, "text/plain");
  response.keep_alive(false);
  response.body() = "OK";
  response.prepare_payload();

  return response;
}
