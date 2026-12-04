
#include "session.h"

#include "caching_proxy_handler.h"
#include "request_router.h"

#include <gtest/gtest.h>

#include <boost/asio.hpp>
#include <boost/beast/http.hpp>
#include <boost/log/core.hpp>
#include <boost/log/utility/setup/console.hpp>

#include <algorithm>
#include <chrono>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

constexpr std::size_t kBodyLimit = 1024 * 1024;

class RecordingHandler : public RequestHandler {
 public:
  Response handle_request(const Request& request) override {
    ++calls;
    last_target = std::string(request.target());
    last_body = request.body();
    Response response{http::status::ok, request.version()};
    response.set(http::field::content_type, "text/plain");
    response.body() = request.body();
    response.keep_alive(false);
    response.prepare_payload();
    return response;
  }

  int calls = 0;
  std::string last_target;
  std::string last_body;
};

class ThrowingHandler : public RequestHandler {
 public:
  Response handle_request(const Request&) override {
    ++calls;
    throw std::runtime_error("Simulated handler failure");
  }

  int calls = 0;
};

class SessionTest : public ::testing::Test {
 protected:
  boost::asio::io_service service_;
  tcp::socket client_{service_};
  std::shared_ptr<RecordingHandler> handler_ =
      std::make_shared<RecordingHandler>();

  void SetUp() override {
    tcp::acceptor acceptor(service_, tcp::endpoint(tcp::v4(), 0));
    client_.connect(tcp::endpoint(boost::asio::ip::address_v4::loopback(),
                                  acceptor.local_endpoint().port()));
    auto connection = std::make_shared<session>(service_, handler_);
    acceptor.accept(connection->socket());
    connection->start();
    client_.non_blocking(true);
  }

  void TearDown() override {
    boost::system::error_code ignored;
    client_.close(ignored);
    service_.restart();
    service_.run();
  }

  void Send(const std::string& bytes) {
    client_.non_blocking(false);
    boost::asio::write(client_, boost::asio::buffer(bytes));
    client_.non_blocking(true);
  }

  // Send large requests incrementally while allowing async reads to progress.
  // Stop if the server closes the connection after rejecting the request.
  void SendLarge(const std::string& bytes) {
    std::size_t offset = 0;
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(5);

    while (offset < bytes.size() &&
           std::chrono::steady_clock::now() < deadline) {
      Pump();

      boost::system::error_code error;
      const std::size_t count = client_.write_some(
          boost::asio::buffer(bytes.data() + offset,
                              bytes.size() - offset),
          error);
      offset += count;

      if (error == boost::asio::error::would_block ||
          error == boost::asio::error::try_again) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }

      if (error == boost::asio::error::broken_pipe ||
          error == boost::asio::error::connection_reset) {
        return;
      }

      ASSERT_FALSE(error) << error.message();
    }

    ASSERT_EQ(offset, bytes.size())
        << "Timed out sending large request";
  }

  void Pump() {
    service_.restart();
    service_.poll();
  }

  void ExpectNoResponse() {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(30);
    do {
      Pump();
      char byte;
      boost::system::error_code error;
      const std::size_t count =
          client_.read_some(boost::asio::buffer(&byte, 1), error);
      ASSERT_EQ(count, 0u);
      ASSERT_TRUE(error == boost::asio::error::would_block ||
                  error == boost::asio::error::try_again)
          << "Server responded or closed before the request was complete";
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);
    EXPECT_EQ(handler_->calls, 0);
  }

  // Read a response from any test client until the server closes its socket.
  std::string ReadSocketUntilClosed(tcp::socket& socket) {
    std::string received;
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(2);

    while (std::chrono::steady_clock::now() < deadline) {
      Pump();

      char buffer[4096];
      boost::system::error_code error;
      const std::size_t count =
          socket.read_some(boost::asio::buffer(buffer), error);
      received.append(buffer, count);

      if (error == boost::asio::error::eof ||
          error == boost::asio::error::connection_reset) {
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

  std::string ReadUntilClosed() {
    return ReadSocketUntilClosed(client_);
  }

  void ExpectOk(const std::string& expected_body) {
    const std::string wire = ReadUntilClosed();
    const auto separator = wire.find("\r\n\r\n");
    ASSERT_NE(separator, std::string::npos);
    EXPECT_EQ(wire.substr(0, wire.find("\r\n")), "HTTP/1.1 200 OK");
    EXPECT_NE(wire.find("Content-Type: text/plain\r\n"),
              std::string::npos);
    EXPECT_NE(wire.find("Connection: close\r\n"),
              std::string::npos);
    EXPECT_NE(
        wire.find("Content-Length: " +
                  std::to_string(expected_body.size()) + "\r\n"),
        std::string::npos);
    EXPECT_EQ(wire.substr(separator + 4), expected_body);
  }

  // Malformed HTTP gets a 400 with a plain-text body, then the server
  // closes the connection.
  void ExpectBadRequest() {
    const std::string wire = ReadUntilClosed();
    const auto separator = wire.find("\r\n\r\n");
    ASSERT_NE(separator, std::string::npos) << wire;
    EXPECT_EQ(wire.substr(0, wire.find("\r\n")),
              "HTTP/1.1 400 Bad Request");
    EXPECT_NE(wire.find("Connection: close\r\n"), std::string::npos);
    EXPECT_EQ(wire.substr(separator + 4), "400 Bad Request\n");
  }

  std::string HeaderWithPadding(std::size_t padding) {
    return "GET / HTTP/1.1\r\nHost: localhost\r\nX-Pad: " +
           std::string(padding, 'x') + "\r\n\r\n";
  }

  std::string ContentLengthRequest(const std::string& body) {
    return "POST /limit HTTP/1.1\r\nHost: localhost\r\nContent-Length: " +
           std::to_string(body.size()) + "\r\n\r\n" + body;
  }

  std::string ChunkedRequest(const std::string& body) {
    const std::size_t chunk_size = 16 * 1024;
    std::string request =
        "POST /limit HTTP/1.1\r\nHost: localhost\r\n"
        "Transfer-Encoding: chunked\r\n\r\n";

    for (std::size_t offset = 0; offset < body.size();
         offset += chunk_size) {
      const std::size_t count =
          std::min(chunk_size, body.size() - offset);

      std::ostringstream size_stream;
      size_stream << std::hex << count;

      request += size_stream.str() + "\r\n";
      request.append(body, offset, count);
      request += "\r\n";
    }

    request += "0\r\n\r\n";
    return request;
  }
};

TEST_F(SessionTest, ParsesGetRequest) {
  Send("GET /hello?q=1 HTTP/1.1\r\nHost: localhost\r\n\r\n");
  ExpectOk("");
  EXPECT_EQ(handler_->calls, 1);
  EXPECT_EQ(handler_->last_target, "/hello?q=1");
}

TEST_F(SessionTest, WaitsForFragmentedHeaders) {
  Send("GET / HTTP/1.1\r\n");
  ExpectNoResponse();
  Send("Host: localhost\r\n\r");
  ExpectNoResponse();
  Send("\n");
  ExpectOk("");
  EXPECT_EQ(handler_->calls, 1);
}

TEST_F(SessionTest, AcceptsLargeHeadersAcrossReads) {
  Send(HeaderWithPadding(4000));
  ExpectOk("");
  EXPECT_EQ(handler_->calls, 1);
}

TEST_F(SessionTest, AcceptsHeadersBelowLimit) {
  Send(HeaderWithPadding(7900));
  ExpectOk("");
  EXPECT_EQ(handler_->calls, 1);
}

TEST_F(SessionTest, RejectsOversizedHeaders) {
  Send(HeaderWithPadding(9000));
  EXPECT_EQ(ReadUntilClosed(), "");
  EXPECT_EQ(handler_->calls, 0);
}

TEST_F(SessionTest, RejectsUnfinishedOversizedHeaders) {
  Send("GET / HTTP/1.1\r\nX-Pad: " + std::string(9000, 'x'));
  EXPECT_EQ(ReadUntilClosed(), "");
  EXPECT_EQ(handler_->calls, 0);
}

TEST_F(SessionTest, WaitsForPostBody) {
  Send("POST /submit HTTP/1.1\r\nHost: localhost\r\n"
       "Content-Length: 11\r\n\r\nhello");
  ExpectNoResponse();
  Send(" world");
  ExpectOk("hello world");
  EXPECT_EQ(handler_->calls, 1);
  EXPECT_EQ(handler_->last_target, "/submit");
  EXPECT_EQ(handler_->last_body, "hello world");
}

TEST_F(SessionTest, HandlesPostBodySplitIntoSmallChunks) {
  Send("POST /chunks HTTP/1.1\r\nHost: localhost\r\n"
       "Content-Length: 10\r\n\r\n");
  for (char c : std::string("123456789")) Send(std::string(1, c));
  ExpectNoResponse();
  Send("0");
  ExpectOk("1234567890");
  EXPECT_EQ(handler_->calls, 1);
}

TEST_F(SessionTest, PreservesBinaryBody) {
  const std::string body("a\0b\xff\r\n", 6);
  Send("POST /binary HTTP/1.1\r\nHost: localhost\r\n"
       "Content-Length: 6\r\n\r\n" + body);
  ExpectOk(body);
  EXPECT_EQ(handler_->last_body, body);
}

TEST_F(SessionTest, RejectsMalformedRequestLine) {
  Send("GARBAGE NOT A REQUEST\r\nFoo: bar\r\n\r\n");
  ExpectBadRequest();
  EXPECT_EQ(handler_->calls, 0);
}

TEST_F(SessionTest, RejectsEmptyHeaderBlock) {
  Send("\r\n\r\n");
  ExpectBadRequest();
  EXPECT_EQ(handler_->calls, 0);
}

TEST_F(SessionTest, RejectsInvalidContentLength) {
  Send("POST / HTTP/1.1\r\nHost: localhost\r\n"
       "Content-Length: nope\r\n\r\n");
  ExpectBadRequest();
  EXPECT_EQ(handler_->calls, 0);
}

TEST_F(SessionTest, ClosesWhenClientDisconnectsMidRequest) {
  Send("GET / HTTP/1.1\r\nHost:");
  ExpectNoResponse();
  client_.shutdown(tcp::socket::shutdown_send);
  EXPECT_EQ(ReadUntilClosed(), "");
  EXPECT_EQ(handler_->calls, 0);
}

TEST_F(SessionTest, ClosesCleanlyOnImmediateDisconnect) {
  client_.shutdown(tcp::socket::shutdown_send);
  EXPECT_EQ(ReadUntilClosed(), "");
  EXPECT_EQ(handler_->calls, 0);
}

TEST_F(SessionTest, RespondsAfterHalfCloseWithCompleteRequest) {
  Send("GET / HTTP/1.1\r\nHost: localhost\r\n\r\n");
  client_.shutdown(tcp::socket::shutdown_send);
  ExpectOk("");
  EXPECT_EQ(handler_->calls, 1);
}

TEST_F(SessionTest, HandlesRequestOneByteAtATime) {
  const std::string request =
      "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n";
  for (char c : request) Send(std::string(1, c));
  ExpectOk("");
  EXPECT_EQ(handler_->calls, 1);
}

TEST_F(SessionTest, HandlesRequestExactly1024Bytes) {
  const std::string request =
      HeaderWithPadding(1024 - HeaderWithPadding(0).size());
  ASSERT_EQ(request.size(), 1024u);
  Send(request);
  ExpectOk("");
}

TEST_F(SessionTest, HandlesRequest1025Bytes) {
  const std::string request =
      HeaderWithPadding(1025 - HeaderWithPadding(0).size());
  ASSERT_EQ(request.size(), 1025u);
  Send(request);
  ExpectOk("");
}

TEST_F(SessionTest, ReusesHandlerAcrossSeparateSessions) {
  // First connection is created by the fixture.
  Send("POST /first HTTP/1.1\r\nHost: localhost\r\n"
       "Content-Length: 5\r\n\r\nfirst");

  ExpectOk("first");
  EXPECT_EQ(handler_->calls, 1);
  EXPECT_EQ(handler_->last_target, "/first");
  EXPECT_EQ(handler_->last_body, "first");

  // Create a second TCP connection with the same handler instance.
  tcp::acceptor acceptor(service_, tcp::endpoint(tcp::v4(), 0));
  tcp::socket second_client(service_);

  second_client.connect(
      tcp::endpoint(boost::asio::ip::address_v4::loopback(),
                    acceptor.local_endpoint().port()));

  auto second_session = std::make_shared<session>(service_, handler_);
  acceptor.accept(second_session->socket());
  second_session->start();

  const std::string request =
      "POST /second HTTP/1.1\r\nHost: localhost\r\n"
      "Content-Length: 6\r\n\r\nsecond";

  boost::asio::write(second_client, boost::asio::buffer(request));
  second_client.non_blocking(true);

  const std::string wire = ReadSocketUntilClosed(second_client);
  const auto separator = wire.find("\r\n\r\n");

  ASSERT_NE(separator, std::string::npos);
  EXPECT_EQ(wire.substr(0, wire.find("\r\n")), "HTTP/1.1 200 OK");
  EXPECT_NE(wire.find("Content-Type: text/plain\r\n"),
            std::string::npos);
  EXPECT_NE(wire.find("Connection: close\r\n"),
            std::string::npos);
  EXPECT_NE(wire.find("Content-Length: 6\r\n"),
            std::string::npos);
  EXPECT_EQ(wire.substr(separator + 4), "second");

  EXPECT_EQ(handler_->calls, 2);
  EXPECT_EQ(handler_->last_target, "/second");
  EXPECT_EQ(handler_->last_body, "second");
}

TEST_F(SessionTest, RedactsProxyQueryInRequestAndResponseLogs) {
  auto router = std::make_shared<RequestRouter>();
  std::string origin_target;
  router->AddRoute("/proxy", std::make_shared<CachingProxyHandler>(
      "/proxy", [&](const Request& request) {
        origin_target = std::string(request.target());
        return Response{http::status::ok, request.version()};
      }));

  tcp::acceptor acceptor(service_, tcp::endpoint(tcp::v4(), 0));
  tcp::socket proxy_client(service_);
  proxy_client.connect({boost::asio::ip::address_v4::loopback(),
                        acceptor.local_endpoint().port()});
  auto proxy_session = std::make_shared<session>(service_, router);
  acceptor.accept(proxy_session->socket());
  proxy_session->start();

  std::ostringstream logs;
  auto sink = boost::log::add_console_log(logs);
  const std::string request =
      "GET /proxy/demo?private_marker=secret HTTP/1.1\r\nHost: localhost\r\n\r\n";
  boost::asio::write(proxy_client, boost::asio::buffer(request));
  proxy_client.non_blocking(true);
  const auto wire = ReadSocketUntilClosed(proxy_client);
  boost::log::core::get()->remove_sink(sink);

  EXPECT_EQ(wire.find("HTTP/1.1 200 OK"), 0u);
  EXPECT_EQ(origin_target, "/demo?private_marker=secret");
  EXPECT_NE(logs.str().find("GET /proxy/demo"), std::string::npos);
  EXPECT_NE(logs.str().find("[ResponseMetrics] code=200 path=/proxy/demo "),
            std::string::npos);
  EXPECT_EQ(logs.str().find("private_marker"), std::string::npos);
}

TEST_F(SessionTest, RecoversFromThrowingHandler) {
  auto throwing_handler = std::make_shared<ThrowingHandler>();

  // The fixture's original session remains available as a healthy connection.
  tcp::acceptor acceptor(service_, tcp::endpoint(tcp::v4(), 0));
  tcp::socket failing_client(service_);

  failing_client.connect(
      tcp::endpoint(boost::asio::ip::address_v4::loopback(),
                    acceptor.local_endpoint().port()));

  auto failing_session = std::make_shared<session>(service_, throwing_handler);
  acceptor.accept(failing_session->socket());
  failing_session->start();

  const std::string request =
      "GET /failure HTTP/1.1\r\nHost: localhost\r\n\r\n";

  boost::asio::write(failing_client, boost::asio::buffer(request));
  failing_client.non_blocking(true);

  const std::string wire = ReadSocketUntilClosed(failing_client);
  const std::string expected_body = "500 Internal Server Error\n";
  const auto separator = wire.find("\r\n\r\n");

  EXPECT_EQ(throwing_handler->calls, 1);
  ASSERT_NE(separator, std::string::npos);

  EXPECT_EQ(wire.substr(0, wire.find("\r\n")),
            "HTTP/1.1 500 Internal Server Error");
  EXPECT_NE(wire.find("Content-Type: text/plain\r\n"),
            std::string::npos);
  EXPECT_NE(wire.find("Connection: close\r\n"),
            std::string::npos);
  EXPECT_NE(
      wire.find("Content-Length: " +
                std::to_string(expected_body.size()) + "\r\n"),
      std::string::npos);
  EXPECT_EQ(wire.substr(separator + 4), expected_body);

  // A separate connection must still work after the handler exception.
  Send("GET /healthy HTTP/1.1\r\nHost: localhost\r\n\r\n");
  ExpectOk("");
  EXPECT_EQ(handler_->calls, 1);
  EXPECT_EQ(handler_->last_target, "/healthy");
}

TEST_F(SessionTest, AcceptsBodyAtLimitWithContentLength) {
  const std::string body(kBodyLimit, 'a');
  SendLarge(ContentLengthRequest(body));
  ExpectOk(body);
  EXPECT_EQ(handler_->calls, 1);
  EXPECT_EQ(handler_->last_target, "/limit");
  EXPECT_EQ(handler_->last_body, body);
}

TEST_F(SessionTest, RejectsBodyAboveLimitWithContentLength) {
  const std::string body(kBodyLimit + 1, 'a');
  SendLarge(ContentLengthRequest(body));
  EXPECT_EQ(ReadUntilClosed(), "");
  EXPECT_EQ(handler_->calls, 0);
}

TEST_F(SessionTest, AcceptsBodyAtLimitWithChunkedEncoding) {
  const std::string body(kBodyLimit, 'b');
  SendLarge(ChunkedRequest(body));
  ExpectOk(body);
  EXPECT_EQ(handler_->calls, 1);
  EXPECT_EQ(handler_->last_target, "/limit");
  EXPECT_EQ(handler_->last_body, body);
}

TEST_F(SessionTest, RejectsBodyAboveLimitWithChunkedEncoding) {
  const std::string body(kBodyLimit + 1, 'b');
  SendLarge(ChunkedRequest(body));
  EXPECT_EQ(ReadUntilClosed(), "");
  EXPECT_EQ(handler_->calls, 0);
}

}  // namespace
