
#include "server.h"
#include "session.h"
#include "echo_handler.h"

#include <boost/bind.hpp>
#include <boost/log/trivial.hpp>
#include <memory>
#include <utility>

// Default constructor preserves existing echo server behavior.
server::server(boost::asio::io_service& io_service, unsigned short port)
    : server(io_service, port, std::make_shared<EchoHandler>()) {
}

// Constructor for injecting a configured request handler/router.
server::server(boost::asio::io_service& io_service,
               unsigned short port,
               std::shared_ptr<RequestHandler> handler)
    : io_service_(io_service),
      acceptor_(io_service, tcp::endpoint(tcp::v4(), port)),
      handler_(std::move(handler))
{
    start_accept();
}

void server::start_accept()
{
    session* new_session = new session(io_service_, handler_);

    acceptor_.async_accept(new_session->socket(),
        boost::bind(&server::handle_accept, this, new_session,
            boost::asio::placeholders::error));
}

void server::handle_accept(session* new_session,
                           const boost::system::error_code& error)
{
    if (!error)
    {
        new_session->start();
        start_accept();
    }
    else
    {
        delete new_session;

        // Don't retry accepting connections after cancellation.
        if (error != boost::asio::error::operation_aborted)
        {
            BOOST_LOG_TRIVIAL(warning) << "Accept error: " << error.message();
            start_accept();
        }
    }
}

unsigned short server::port() const
{
    return acceptor_.local_endpoint().port();
}

void server::stop()
{
    boost::system::error_code error;
    acceptor_.close(error);
}
