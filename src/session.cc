
#include "session.h"
#include <boost/bind.hpp>
#include <algorithm>

session::session(boost::asio::io_service& io_service)
            : socket_(io_service) {
}

tcp::socket& session::socket()
{
    return socket_;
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
                delete this;
                return;
            }
            start();
            return;
        }

        // Handle one header-only GET per connection, including its delimiter.
        request_.resize(end + 4);
        response_ = "HTTP/1.1 200 OK\r\n"
                    "Content-Type: text/plain\r\n"
                    "Content-Length: " + std::to_string(request_.size()) +
                    "\r\nConnection: close\r\n\r\n" + request_;

        // The response storage must outlive the asynchronous write.
        boost::asio::async_write(socket_, boost::asio::buffer(response_),
            boost::bind(&session::handle_write, this,
                boost::asio::placeholders::error));
    }
    else
    {
        delete this;
    }
}

void session::handle_write(const boost::system::error_code& /*error*/)
{
    // Destroying the socket closes the connection on success or write failure.
    delete this;
}
