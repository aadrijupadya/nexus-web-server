
#include "echo_handler.h"

#include <gtest/gtest.h>

#include <sstream>
#include <string>

namespace {

Request MakeRequest(http::verb method,
                    const std::string& target,
                    const std::string& body = "") {
  Request request{method, target, 11};
  request.set(http::field::host, "localhost");
  request.body() = body;
  request.prepare_payload();
  return request;
}

std::string SerializeRequest(const Request& request) {
  std::ostringstream stream;
  stream << request;
  return stream.str();
}

}  // namespace

TEST(EchoHandlerTest, ReturnsSerializedRequest) {
  EchoHandler handler;
  Request request = MakeRequest(http::verb::get, "/echo");

  Response response = handler.handle_request(request);

  EXPECT_EQ(response.result(), http::status::ok);
  EXPECT_EQ(response.body(), SerializeRequest(request));
}

TEST(EchoHandlerTest, ReturnsCorrectHeaders) {
  EchoHandler handler;
  Request request = MakeRequest(http::verb::get, "/echo");

  Response response = handler.handle_request(request);

  EXPECT_EQ(response.version(), 11u);
  EXPECT_EQ(response[http::field::content_type], "text/plain");
  EXPECT_FALSE(response.keep_alive());
  EXPECT_EQ(
    std::stoull(std::string(response[http::field::content_length])),
    response.body().size());
}

TEST(EchoHandlerTest, EchoesRequestWithBody) {
  EchoHandler handler;
  Request request = MakeRequest(
      http::verb::post, "/echo", "hello from POST");

  Response response = handler.handle_request(request);

  EXPECT_EQ(response.result(), http::status::ok);
  EXPECT_EQ(response.body(), SerializeRequest(request));
  EXPECT_NE(response.body().find("hello from POST"),
            std::string::npos);
}

TEST(EchoHandlerTest, PreservesHttpVersion) {
  EchoHandler handler;
  Request request{http::verb::get, "/echo", 10};

  Response response = handler.handle_request(request);

  EXPECT_EQ(response.version(), 10u);
  EXPECT_EQ(response.result(), http::status::ok);
}

TEST(EchoHandlerTest, HandlesMultipleRequests) {
  EchoHandler handler;

  Request first = MakeRequest(http::verb::get, "/first");
  Request second = MakeRequest(http::verb::get, "/second");

  Response first_response = handler.handle_request(first);
  Response second_response = handler.handle_request(second);

  EXPECT_NE(first_response.body(), second_response.body());
  EXPECT_EQ(first_response.body(), SerializeRequest(first));
  EXPECT_EQ(second_response.body(), SerializeRequest(second));
}
