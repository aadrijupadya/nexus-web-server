
#include "session.h"

#include "echo_handler.h"
#include "server.h"

#include <boost/beast/http.hpp>
#include <boost/log/trivial.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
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

// True for errors where the client sent bytes that are not valid HTTP.
// Size-limit errors and client disconnects are excluded: those keep
// closing the connection without a response.
bool IsMalformedRequest(const boost::system::error_code& error) {
  return error == http::error::bad_line_ending ||
         error == http::error::bad_method ||
         error == http::error::bad_target ||
         error == http::error::bad_version ||
         error == http::error::bad_field ||
         error == http::error::bad_value ||
         error == http::error::bad_content_length ||
         error == http::error::bad_transfer_encoding ||
         error == http::error::bad_chunk ||
         error == http::error::bad_chunk_extension ||
         error == http::error::bad_obs_fold ||
         error == http::error::unexpected_body;
}

// One machine-parsable line per response. Log-based metrics in Google
// Cloud match on the [ResponseMetrics] marker and extract fields with
// regular expressions such as code=(\d{3}). Keep the format stable:
// space-separated key=value pairs, no spaces inside values.
// latency_ms runs from the end of the read to the response being ready,
// so it includes any time the request waited for a worker thread.
void LogResponseMetrics(unsigned code, const std::string& path,
                        const std::string& ip, const std::string& handler,
                        std::chrono::steady_clock::time_point start) {
  const auto latency_us =
      std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now() - start).count();

  BOOST_LOG_TRIVIAL(info)
      << "[ResponseMetrics] code=" << code
      << " path=" << (path.empty() ? "-" : path)
      << " ip=" << ip
      << " handler=" << handler
      << " latency_ms=" << (latency_us / 1000) << "."
      << (latency_us % 1000) / 100;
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
  const auto start = std::chrono::steady_clock::now();

  if (error && IsMalformedRequest(error)) {
    // Invalid HTTP (probes, bots, garbage bytes): answer 400 here, before
    // dispatch, so these show up in the response-code metrics instead of
    // vanishing. No handler runs, so no worker thread is needed.
    BOOST_LOG_TRIVIAL(warning)
        << "Malformed request from " << ClientAddress(socket_)
        << ": " << error.message();

    Response bad_request{http::status::bad_request, 11};
    bad_request.set(http::field::content_type, "text/plain");
    bad_request.keep_alive(false);
    bad_request.body() = "400 Bad Request\n";
    bad_request.prepare_payload();
    response_.reset(new Response(std::move(bad_request)));

    LogResponseMetrics(response_->result_int(), "-",
                       ClientAddress(socket_), "None", start);

    write_response();
    return;
  }

  if (error) {
    BOOST_LOG_TRIVIAL(warning)
        << "HTTP read error from " << ClientAddress(socket_)
        << ": " << error.message();

    return;
  }

  if (!owner_) {
    process_request(parser_.release(), start);
    write_response();
    return;
  }

  try {
    owner_->dispatch(
        [self = shared_from_this(), request = parser_.release(),
         start]() mutable {
          auto connection = std::move(self);
          connection->process_request(std::move(request), start);
          connection->io_service_.post(
              [connection] { connection->write_response(); });
        });
  } catch (const std::exception& exception) {
    BOOST_LOG_TRIVIAL(error)
        << "Could not dispatch request: " << exception.what();
  }
}

void session::process_request(Request request,
                              std::chrono::steady_clock::time_point start) {
  // Look up the name before running the handler so a 500 response can still
  // be attributed to the handler that threw.
  const std::string handler_name = handler_->HandlerName(request);
  std::string log_target(request.target());
  if (handler_->RedactQueryInLogs(request)) {
    log_target = log_target.substr(0, log_target.find_first_of("?#"));
  }
  BOOST_LOG_TRIVIAL(info)
      << "Request from " << ClientAddress(socket_)
      << ": " << request.method_string()
      << " " << log_target;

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

  LogResponseMetrics(response_->result_int(), log_target,
                     ClientAddress(socket_), handler_name, start);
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
