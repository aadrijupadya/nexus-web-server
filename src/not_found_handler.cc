#include "not_found_handler.h"

// Body is "404 Not Found\n" (14 bytes); prepare_payload sets the
// matching Content-Length.
Response NotFoundHandler::handle_request(const Request& request) {
  Response response{http::status::not_found, request.version()};

  response.set(http::field::content_type, "text/plain");
  response.keep_alive(false);
  response.body() = "404 Not Found\n";
  response.prepare_payload();

  return response;
}
