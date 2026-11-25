#include "health_handler.h"

#include <gtest/gtest.h>
#include <string>

namespace {

Request MakeRequest(const std::string& path,
                    http::verb method = http::verb::get) {
  Request request{method, path, 11};
  request.set(http::field::host, "localhost");
  return request;
}

}  // namespace

TEST(HealthHandlerTest, ReturnsOkStatus) {
  HealthHandler handler;
  EXPECT_EQ(handler.handle_request(MakeRequest("/health")).result(),
            http::status::ok);
}

TEST(HealthHandlerTest, BodyIsExactlyOk) {
  HealthHandler handler;
  EXPECT_EQ(handler.handle_request(MakeRequest("/health")).body(), "OK");
}

TEST(HealthHandlerTest, PlainTextWithMatchingContentLength) {
  HealthHandler handler;
  Response response = handler.handle_request(MakeRequest("/health"));

  EXPECT_EQ(response[http::field::content_type], "text/plain");
  EXPECT_EQ(response[http::field::content_length], "2");
}

TEST(HealthHandlerTest, ReturnsOkForAnyMethodAndSubpath) {
  HealthHandler handler;
  for (http::verb method : {http::verb::get, http::verb::head,
                            http::verb::post}) {
    EXPECT_EQ(handler.handle_request(MakeRequest("/health/x?y=1", method))
                  .result(),
              http::status::ok);
  }
}

TEST(HealthHandlerTest, EchoesRequestVersion) {
  HealthHandler handler;
  Request request{http::verb::get, "/health", 10};
  EXPECT_EQ(handler.handle_request(request).version(), 10u);
}

TEST(HealthHandlerTest, ReportsItsName) {
  HealthHandler handler;
  EXPECT_EQ(handler.HandlerName(MakeRequest("/health")), "HealthHandler");
}
