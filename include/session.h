
#ifndef SESSION_H
#define SESSION_H

#include <chrono>
#include <cstddef>
#include <memory>

#include <boost/asio.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/http.hpp>

#include "request_handler.h"

using boost::asio::ip::tcp;

class server;

class session : public std::enable_shared_from_this<session> {
 public:
  explicit session(boost::asio::io_service& io_service);

  session(boost::asio::io_service& io_service,
          std::shared_ptr<RequestHandler> handler,
          server* owner = nullptr);

  tcp::socket& socket();
  void start();

 private:
  void handle_read(const boost::system::error_code& error,
                   std::size_t bytes_transferred);

  void handle_write(const boost::system::error_code& error,
                    std::size_t bytes_transferred);

  // Runs the handler and logs the [ResponseMetrics] line. start is when
  // the request finished reading, so latency includes any queue wait.
  void process_request(Request request,
                       std::chrono::steady_clock::time_point start);
  void write_response();

  boost::asio::io_service& io_service_;
  tcp::socket socket_;

  // Buffers incoming HTTP data across asynchronous reads.
  boost::beast::flat_buffer buffer_;

  // Parses structured HTTP requests, including headers and body.
  http::request_parser<http::string_body> parser_;

  // Response must remain alive until asynchronous writing finishes.
  std::unique_ptr<Response> response_;

  // Shared handler, potentially reused across multiple sessions.
  std::shared_ptr<RequestHandler> handler_;
  server* owner_;
};

#endif
