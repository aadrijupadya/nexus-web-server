
#include "session.h"

#include "echo_handler.h"

#include <boost/beast/http.hpp>
#include <boost/log/trivial.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <algorithm>
#include <sstream>
#include <utility>

namespace {

constexpr std::size_t kMaxHeaderBytes = 8 * 1024;
constexpr std::uint64_t kMaxBodyBytes = 1024 * 1024;

std::string ClientAddress(const tcp::socket& socket) {
  boost::system::error_code error;
  const auto endpoint = socket.remote_endpoint(error);

  if (error) {
    return "unknown";
  }

  return endpoint.address().to_string();
}

}  // namespace

session::session(boost::asio::io_service& io_service)
    : session(io_service, std::make_shared<EchoHandler>()) {}

session::session(boost::asio::io_service& io_service,
                 std::shared_ptr<RequestHandler> handler)
    : socket_(io_service),
      handler_(std::move(handler)) {
  parser_.header_limit(kMaxHeaderBytes);
  parser_.body_limit(kMaxBodyBytes);
}

tcp::socket& session::socket() {
  return socket_;
}

void session::start() {
  // Reads until a complete HTTP message, including its body, is parsed.
  http::async_read(
      socket_, buffer_, parser_,
      [this](const boost::system::error_code& error,
             std::size_t bytes_transferred) {
        handle_read(error, bytes_transferred);
      });
}

void session::handle_read(const boost::system::error_code& error,
                          std::size_t /*bytes_transferred*/) {
  if (error) {
    BOOST_LOG_TRIVIAL(warning)
        << "HTTP read error from " << ClientAddress(socket_)
        << ": " << error.message();

    delete this;
    return;
  }

  Request request = parser_.release();

  BOOST_LOG_TRIVIAL(info)
      << "Request from " << ClientAddress(socket_)
      << ": " << request.method_string()
      << " " << request.target();

  try {
    Response result = handler_->handle_request(request);

    // Explicitly close after one request, matching existing behavior.
    result.keep_alive(false);
    result.prepare_payload();

    response_.reset(new Response(std::move(result)));
  } catch (const std::exception& exception) {
    BOOST_LOG_TRIVIAL(error)
        << "Request handler failed: " << exception.what();

    Response failure{http::status::internal_server_error,
                     request.version()};
    failure.set(http::field::content_type, "text/plain");
    failure.keep_alive(false);
    failure.body() = "500 Internal Server Error\n";
    failure.prepare_payload();

    response_.reset(new Response(std::move(failure)));
  }

  http::async_write(
      socket_, *response_,
      [this](const boost::system::error_code& write_error,
             std::size_t bytes_transferred) {
        handle_write(write_error, bytes_transferred);
      });
}

void session::handle_write(const boost::system::error_code& error,
                           std::size_t /*bytes_transferred*/) {
  if (error) {
    BOOST_LOG_TRIVIAL(warning)
        << "HTTP write error to " << ClientAddress(socket_)
        << ": " << error.message();
  }

  // Destroying the session closes the socket.
  delete this;
}
