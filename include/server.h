
#ifndef SERVER_H
#define SERVER_H

#include <cstdlib>
#include <functional>
#include <future>
#include <list>
#include <memory>
#include <boost/asio.hpp>
#include "request_handler.h"

using boost::asio::ip::tcp;

class session;

class server {
public:
    server(boost::asio::io_service& io_service, unsigned short port);
    server(boost::asio::io_service& io_service,
           unsigned short port,
           std::shared_ptr<RequestHandler> handler);

    unsigned short port() const;
    void stop();

private:
    friend class session;
    void dispatch(std::function<void()> request);

    void start_accept();
    void handle_accept(std::shared_ptr<session> new_session,
                       const boost::system::error_code& error);

    boost::asio::io_service& io_service_;
    tcp::acceptor acceptor_;
    std::shared_ptr<RequestHandler> handler_;
    // The futures join outstanding request threads before the server is destroyed.
    std::list<std::future<void>> requests_;
};

#endif
