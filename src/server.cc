#include "server.h"
#include "session.h"

#include <boost/bind.hpp>

server::server(boost::asio::io_service& io_service, unsigned short port)
    : io_service_(io_service),
      acceptor_(io_service, tcp::endpoint(tcp::v4(), port))
{
    start_accept();
}

void server::start_accept()
{
    session* new_session = new session(io_service_);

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
    else { 
        delete new_session; 
        //don't unconditionally retry start_accept, especially on cancels
        if (error != boost::asio::error::operation_aborted) {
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