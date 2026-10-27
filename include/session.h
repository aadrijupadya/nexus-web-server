#ifndef SESSION_H
#define SESSION_H

#include <cstdlib>
#include <string>
#include <memory>
#include "request_handler.h"
#include <boost/asio.hpp>

using boost::asio::ip::tcp;

class session {
    public:
        session(boost::asio::io_service& io_service);
        session(boost::asio::io_service& io_service,
                std::shared_ptr<RequestHandler> handler);
        tcp::socket& socket();

        void start();
    private:
        void handle_read(const boost::system::error_code& error, size_t bytes_transferred);
        void handle_write(const boost::system::error_code& error);
        tcp::socket socket_;
        enum {max_length=1024};
        enum {max_header_length=8 * 1024};
        char data_[max_length];
        std::string request_;
        std::string response_;
        std::shared_ptr<RequestHandler> handler_;
};

#endif