#include "not_found_handler.h"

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

TEST(NotFoundHandlerTest, ReturnsNotFoundStatus) {
  NotFoundHandler handler;
  EXPECT_EQ(handler.handle_request(MakeRequest("/missing")).result(),
            http::status::not_found);
}

TEST(NotFoundHandlerTest, BodyIsNonEmptyPlainText) {
  NotFoundHandler handler;
  Response response = handler.handle_request(MakeRequest("/missing"));

  EXPECT_FALSE(response.body().empty());
  EXPECT_EQ(response[http::field::content_type], "text/plain");
}

TEST(NotFoundHandlerTest, ContentLengthMatchesBody) {
  NotFoundHandler handler;
  Response response = handler.handle_request(MakeRequest("/missing"));

  EXPECT_EQ(response[http::field::content_length],
            std::to_string(response.body().size()));
}

TEST(NotFoundHandlerTest, SameResponseForDifferentPaths) {
  NotFoundHandler handler;
  Response a = handler.handle_request(MakeRequest("/a"));
  Response b = handler.handle_request(MakeRequest("/b/c?x=1"));

  EXPECT_EQ(a.result(), b.result());
  EXPECT_EQ(a.body(), b.body());
}

TEST(NotFoundHandlerTest, ReturnsNotFoundForAnyMethod) {
  NotFoundHandler handler;
  for (http::verb method : {http::verb::get, http::verb::post,
                            http::verb::put, http::verb::delete_}) {
    EXPECT_EQ(handler.handle_request(MakeRequest("/x", method)).result(),
              http::status::not_found);
  }
}

TEST(NotFoundHandlerTest, EchoesRequestVersion) {
  NotFoundHandler handler;
  Request request{http::verb::get, "/x", 10};
  EXPECT_EQ(handler.handle_request(request).version(), 10u);
}

TEST(NotFoundHandlerTest, HandlesRepeatedRequestsStatelessly) {
  NotFoundHandler handler;
  Response first = handler.handle_request(MakeRequest("/one"));
  Response second = handler.handle_request(MakeRequest("/two"));

  EXPECT_EQ(first.body(), second.body());
}
