
#include "server.h"
#include "session.h"
#include "echo_handler.h"

#include <chrono>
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
    auto new_session = std::make_shared<session>(io_service_, handler_, this);

    acceptor_.async_accept(new_session->socket(),
        [this, new_session](const boost::system::error_code& error) {
            handle_accept(new_session, error);
        });
}

void server::handle_accept(std::shared_ptr<session> new_session,
                           const boost::system::error_code& error)
{
    if (!error)
    {
        new_session->start();
        start_accept();
    }
    else
    {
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

void server::dispatch(std::function<void()> request)
{
    requests_.remove_if([](const std::future<void>& worker) {
        return worker.wait_for(std::chrono::seconds(0)) ==
               std::future_status::ready;
    });
    requests_.push_back(std::async(std::launch::async, std::move(request)));
}
