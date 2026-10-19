#include "server.h"

#include <gtest/gtest.h>
#include <boost/asio.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <thread>

using boost::asio::ip::tcp;

class ServerTest : public ::testing::Test {
protected:
    boost::asio::io_service service_;
    std::unique_ptr<server> server_;

    void StartServer() {
        // Port 0 lets the OS choose an available port.
        server_.reset(new server(service_, 0));
    }

    void Pump() {
        service_.reset();
        service_.poll();
    }

    void Connect(tcp::socket& client) {
        client.connect(tcp::endpoint(
            boost::asio::ip::address_v4::loopback(),
            server_->port()));
    }

    std::string SendRequest(tcp::socket& client,
                            const std::string& request) {
        boost::asio::write(client, boost::asio::buffer(request));
        client.non_blocking(true);

        std::string response;

        const auto deadline =
            std::chrono::steady_clock::now() +
            std::chrono::seconds(2);

        while (std::chrono::steady_clock::now() < deadline) {
            Pump();

            char buffer[4096];
            boost::system::error_code error;

            size_t count = client.read_some(
                boost::asio::buffer(buffer), error);

            response.append(buffer, count);

            if (error == boost::asio::error::eof) {
                return response;
            }

            if (error &&
                error != boost::asio::error::would_block &&
                error != boost::asio::error::try_again) {
                ADD_FAILURE() << error.message();
                return response;
            }

            std::this_thread::sleep_for(
                std::chrono::milliseconds(1));
        }

        ADD_FAILURE() << "Timed out waiting for server response";
        return response;
    }

    void ExpectEcho(const std::string& response,
                    const std::string& request) {
        const auto separator = response.find("\r\n\r\n");

        ASSERT_NE(separator, std::string::npos);

        EXPECT_EQ(
            response.substr(0, response.find("\r\n")),
            "HTTP/1.1 200 OK");

        EXPECT_EQ(
            response.substr(separator + 4),
            request);

        EXPECT_NE(
            response.find(
                "Content-Length: " +
                std::to_string(request.size())),
            std::string::npos);
    }

    void TearDown() override {
        if (server_) {
            // Cancel the pending accept while the server is alive.
            server_->stop();

            // Process cancellation before destroying the server.
            Pump();

            server_.reset();
        }
    }
};


//  test 1 to make sure server accepted connection and handles HTTP request
TEST_F(ServerTest, AcceptsConnectionAndEchoesRequest) {
    StartServer();

    tcp::socket client(service_);
    Connect(client);

    const std::string request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    const std::string response = SendRequest(client, request);

    ExpectEcho(response, request);
}


// test 2 to make sure server keeps accepting connections after first
TEST_F(ServerTest, AcceptsSequentialConnections) {
    StartServer();

    for (int i = 0; i < 3; ++i) {
        tcp::socket client(service_);
        Connect(client);

        const std::string request =
            "GET /request" + std::to_string(i) +
            " HTTP/1.1\r\n"
            "Host: localhost\r\n"
            "\r\n";

        const std::string response = SendRequest(client, request);

        ExpectEcho(response, request);
    }
}


// test 3 to make sure binding to occupied port throws exception
TEST_F(ServerTest, RejectsOccupiedPort) {
    StartServer();

    const unsigned short occupied_port = server_->port();

    EXPECT_THROW(
        {
            server duplicate(service_, occupied_port);
        },
        boost::system::system_error);
}


// test 4 to make sure stopping server closes listening socket
TEST_F(ServerTest, StopsAcceptingAfterShutdown) {
    StartServer();

    const unsigned short port = server_->port();

    server_->stop();
    Pump();

    tcp::socket client(service_);
    boost::system::error_code error;

    client.connect(
        tcp::endpoint(
            boost::asio::ip::address_v4::loopback(),
            port),
        error);

    EXPECT_EQ(error, boost::asio::error::connection_refused);
}