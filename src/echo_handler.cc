#include "echo_handler.h"

#include <string>

std::string EchoHandler::HandleRequest(
    const std::string& request) {
  return "HTTP/1.1 200 OK\r\n"
         "Content-Type: text/plain\r\n"
         "Content-Length: " + std::to_string(request.size()) +
         "\r\nConnection: close\r\n\r\n" + request;
}