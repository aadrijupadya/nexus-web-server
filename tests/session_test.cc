#include "session.h"

#include <gtest/gtest.h>
#include <chrono>
#include <thread>

// Use real loopback sockets on an assigned port, and drive the asynchronous
// session from the test thread so no server process or fixed port is needed.
class SessionTest : public ::testing::Test {
protected:
    boost::asio::io_service service_;
    tcp::socket client_{service_};

    void SetUp() override {
        tcp::acceptor acceptor(service_, tcp::endpoint(tcp::v4(), 0));
        client_.connect(tcp::endpoint(boost::asio::ip::address_v4::loopback(),
                                     acceptor.local_endpoint().port()));
        session* connection = new session(service_);
        acceptor.accept(connection->socket());
        connection->start();
    }

    void TearDown() override {
        boost::system::error_code ignored;
        client_.close(ignored);
        service_.reset();
        service_.run();
    }

    void Send(const std::string& bytes) {
        client_.non_blocking(false);
        boost::asio::write(client_, boost::asio::buffer(bytes));
        client_.non_blocking(true);
    }

    void Pump() {
        service_.reset();
        service_.poll();
    }

    void ExpectNoResponse() {
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(50);
        do {
            Pump();
            char byte;
            boost::system::error_code error;
            client_.read_some(boost::asio::buffer(&byte, 1), error);
            ASSERT_TRUE(error == boost::asio::error::would_block ||
                        error == boost::asio::error::try_again)
                << "Server responded or closed before the request was complete";
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() < deadline);
    }

    std::string ReadUntilClosed() {
        std::string received;
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::seconds(2);
        while (std::chrono::steady_clock::now() < deadline) {
            Pump();
            char buffer[4096];
            boost::system::error_code error;
            const size_t count = client_.read_some(boost::asio::buffer(buffer), error);
            received.append(buffer, count);
            if (error == boost::asio::error::eof) {
                return received;
            }
            if (error && error != boost::asio::error::would_block &&
                error != boost::asio::error::try_again) {
                ADD_FAILURE() << error.message();
                return received;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ADD_FAILURE() << "Timed out waiting for the connection to close";
        return received;
    }

    void ExpectEcho(const std::string& request) {
        const std::string response = ReadUntilClosed();
        const auto separator = response.find("\r\n\r\n");
        ASSERT_NE(separator, std::string::npos);
        EXPECT_EQ(response.substr(0, response.find("\r\n")), "HTTP/1.1 200 OK");
        const std::string headers = response.substr(0, separator + 2);
        EXPECT_NE(headers.find("\r\nContent-Type: text/plain\r\n"), std::string::npos);
        EXPECT_NE(headers.find("\r\nContent-Length: " + std::to_string(request.size()) +
                               "\r\n"), std::string::npos);
        EXPECT_NE(headers.find("\r\nConnection: close\r\n"), std::string::npos);
        EXPECT_EQ(response.substr(separator + 4), request);
    }

    std::string RequestOfSize(size_t size) {
        const std::string prefix = "GET / HTTP/1.1\r\nHost: localhost\r\nX-Pad: ";
        return prefix + std::string(size - prefix.size() - 4, 'x') + "\r\n\r\n";
    }
};

TEST_F(SessionTest, EchoesRawGetWithCorrectHeaders) {
    const std::string request = "GET /hello?q=1 HTTP/1.1\r\nHost: localhost\r\n"
                                "X-Test:  preserve spaces  \r\n\r\n";
    Send(request);
    ExpectEcho(request);
}

TEST_F(SessionTest, WaitsForFragmentedRequestAndDelimiter) {
    const std::string first = "GET / HTTP/1.1\r\n";
    const std::string second = "Host: localhost\r\n\r";
    Send(first);
    ExpectNoResponse();
    Send(second);
    ExpectNoResponse();
    Send("\n");
    ExpectEcho(first + second + "\n");
}

TEST_F(SessionTest, EchoesRequestLargerThanReadBuffer) {
    const std::string request = RequestOfSize(4096);
    Send(request);
    ExpectEcho(request);
}

TEST_F(SessionTest, AcceptsExactHeaderLimitWithSplitDelimiter) {
    const std::string request = RequestOfSize(8192);
    Send(request.substr(0, request.size() - 1));
    ExpectNoResponse();
    Send(request.substr(request.size() - 1));
    ExpectEcho(request);
}

TEST_F(SessionTest, ClosesForHeadersOneByteOverLimit) {
    Send(RequestOfSize(8193));
    EXPECT_EQ(ReadUntilClosed(), "");
}

TEST_F(SessionTest, ClosesForUnfinishedHeadersOverLimit) {
    Send(std::string(8192, 'x'));
    ExpectNoResponse();
    Send("x");
    EXPECT_EQ(ReadUntilClosed(), "");
}

TEST_F(SessionTest, ClosesWhenClientDisconnectsMidRequest) {
    Send("GET / HTTP/1.1\r\nHost:");
    ExpectNoResponse();
    client_.shutdown(tcp::socket::shutdown_send);
    EXPECT_EQ(ReadUntilClosed(), "");
}
