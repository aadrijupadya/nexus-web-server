#include "echo_handler.h"

#include <boost/beast/http.hpp>
#include <sstream>

Response EchoHandler::handle_request(const Request& request) {
  Response response{http::status::ok, request.version()};

  response.set(http::field::content_type, "text/plain");
  response.keep_alive(false);

  // Reconstruct the request from its structured representation.
  // The original raw HTTP bytes are intentionally not retained.
  std::ostringstream stream;
  stream << request;
  response.body() = stream.str();

  response.prepare_payload();
  return response;
}
