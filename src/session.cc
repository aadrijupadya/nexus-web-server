
#include "session.h"

#include "echo_handler.h"
#include "server.h"

#include <boost/beast/http.hpp>
#include <boost/log/trivial.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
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
                 std::shared_ptr<RequestHandler> handler, server* owner)
    : io_service_(io_service),
      socket_(io_service),
      handler_(std::move(handler)),
      owner_(owner) {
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
      [self = shared_from_this()](const boost::system::error_code& error,
                                 std::size_t bytes_transferred) {
        self->handle_read(error, bytes_transferred);
      });
}

void session::handle_read(const boost::system::error_code& error,
                          std::size_t /*bytes_transferred*/) {
  if (error) {
    BOOST_LOG_TRIVIAL(warning)
        << "HTTP read error from " << ClientAddress(socket_)
        << ": " << error.message();

    return;
  }

  if (!owner_) {
    process_request(parser_.release());
    write_response();
    return;
  }

  try {
    owner_->dispatch(
        [self = shared_from_this(), request = parser_.release()]() mutable {
          auto connection = std::move(self);
          connection->process_request(std::move(request));
          connection->io_service_.post(
              [connection] { connection->write_response(); });
        });
  } catch (const std::exception& exception) {
    BOOST_LOG_TRIVIAL(error)
        << "Could not dispatch request: " << exception.what();
  }
}

void session::process_request(Request request) {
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
}

void session::write_response() {
  http::async_write(
      socket_, *response_,
      [self = shared_from_this()](const boost::system::error_code& write_error,
                                 std::size_t bytes_transferred) {
        self->handle_write(write_error, bytes_transferred);
      });
}

void session::handle_write(const boost::system::error_code& error,
                           std::size_t /*bytes_transferred*/) {
  if (error) {
    BOOST_LOG_TRIVIAL(warning)
        << "HTTP write error to " << ClientAddress(socket_)
        << ": " << error.message();
  }
  boost::system::error_code ignored;
  socket_.close(ignored);
}
