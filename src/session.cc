#include "session.h"
#include "echo_handler.h"
#include <boost/bind.hpp>
#include <boost/log/trivial.hpp>
#include <algorithm>
#include <utility>

session::session(boost::asio::io_service& io_service)
    : session(io_service, std::make_shared<EchoHandler>()) {
}

session::session(boost::asio::io_service& io_service,
                 std::shared_ptr<RequestHandler> handler)
    : socket_(io_service), handler_(std::move(handler)) {
}

tcp::socket& session::socket()
{
    return socket_;
}

// Returns the remote client's IP address for logging, or "unknown" if the
// socket is not connected (e.g. in a unit test using a bare socket).
static std::string ClientAddress(const tcp::socket& socket)
{
    try
    {
        return socket.remote_endpoint().address().to_string();
    }
    catch (...)
    {
        return "unknown";
    }
}

void session::start()
{
    socket_.async_read_some(boost::asio::buffer(data_, max_length),
        boost::bind(&session::handle_read, this,
        boost::asio::placeholders::error,
        boost::asio::placeholders::bytes_transferred));
}

void session::handle_read(const boost::system::error_code& error,
    size_t bytes_transferred)
{
    if (!error)
    {
        // Bound stored headers even when the client never sends a delimiter.
        const size_t remaining = max_header_length - request_.size();
        request_.append(data_, std::min(bytes_transferred, remaining));
        const std::string::size_type end = request_.find("\r\n\r\n");
        if (end == std::string::npos)
        {
            if (bytes_transferred > remaining)
            {
                // The client sent more than 8KB of headers with no blank
                // line: an invalid request, so log it and drop the session.
                BOOST_LOG_TRIVIAL(warning) << "Invalid request from "
                    << ClientAddress(socket_)
                    << ": header exceeded 8KB without terminator";
                delete this;
                return;
            }
            start();
            return;
        }

        // Handle one header-only GET per connection, including its delimiter.
        request_.resize(end + 4);

        // Log the request line with the client's IP so requests for the
        // same URL from different computers are differentiable in the log.
        const std::string request_line =
            request_.substr(0, request_.find("\r\n"));
        BOOST_LOG_TRIVIAL(info) << "Request from " << ClientAddress(socket_)
                                << ": " << request_line;

        response_ = handler_->HandleRequest(request_);

        // The response storage must outlive the asynchronous write.
        boost::asio::async_write(socket_, boost::asio::buffer(response_),
            boost::bind(&session::handle_write, this,
                boost::asio::placeholders::error));
    }
    else
    {
        BOOST_LOG_TRIVIAL(warning) << "Read error from "
            << ClientAddress(socket_) << ": " << error.message();
        delete this;
    }
}

void session::handle_write(const boost::system::error_code& error)
{
    if (error)
    {
        BOOST_LOG_TRIVIAL(warning) << "Write error to "
            << ClientAddress(socket_) << ": " << error.message();
    }
    // Destroying the socket closes the connection on success or write failure.
    delete this;
}