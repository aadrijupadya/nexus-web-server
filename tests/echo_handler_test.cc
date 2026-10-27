#include "echo_handler.h"
#include "gtest/gtest.h"

TEST(EchoHandlerTest, ReturnsOriginalRequest) {
  EchoHandler handler;
  const std::string request =
      "GET /echo HTTP/1.1\r\nHost: localhost\r\n\r\n";

  const std::string response = handler.HandleRequest(request);

  EXPECT_EQ(
      response.substr(response.find("\r\n\r\n") + 4),
      request);
}

TEST(EchoHandlerTest, ReturnsCorrectHeaders) {
  EchoHandler handler;
  const std::string request = "GET /echo HTTP/1.1\r\n\r\n";

  const std::string response = handler.HandleRequest(request);

  EXPECT_EQ(response.find("HTTP/1.1 200 OK\r\n"), 0u);
  EXPECT_NE(response.find("Content-Type: text/plain\r\n"),
            std::string::npos);
  EXPECT_NE(response.find(
      "Content-Length: " + std::to_string(request.size()) + "\r\n"),
      std::string::npos);
}

TEST(EchoHandlerTest, HandlesEmptyRequest) {
  EchoHandler handler;
  const std::string response = handler.HandleRequest("");

  EXPECT_NE(response.find("Content-Length: 0\r\n"),
            std::string::npos);
  EXPECT_EQ(response.substr(response.find("\r\n\r\n") + 4), "");
}