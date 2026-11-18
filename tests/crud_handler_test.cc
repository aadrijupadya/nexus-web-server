#include "crud_handler.h"

#include "fake_crud_store.h"

#include <gtest/gtest.h>

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

Request MakeRequest(http::verb method, const std::string& target,
                    const std::string& body = "") {
  Request request{method, target, 11};
  request.set(http::field::host, "localhost");
  request.body() = body;
  request.prepare_payload();
  return request;
}

// A store where every call throws, used to check how the handler maps
// store exceptions to status codes.
class ThrowingCrudStore : public CrudStore {
 public:
  explicit ThrowingCrudStore(bool invalid_entity)
      : invalid_entity_(invalid_entity) {}

  Id Create(const std::string&, const std::string&) override { Fail(); }
  boost::optional<std::string> Read(const std::string&, Id) const override {
    Fail();
  }
  PutResult Put(const std::string&, Id, const std::string&) override {
    Fail();
  }
  bool Delete(const std::string&, Id) override { Fail(); }
  std::vector<Id> List(const std::string&) const override { Fail(); }

 private:
  [[noreturn]] void Fail() const {
    if (invalid_entity_) throw std::invalid_argument("bad entity");
    throw std::runtime_error("disk failure");
  }

  bool invalid_entity_;
};

class CrudHandlerTest : public ::testing::Test {
 protected:
  Response Send(http::verb method, const std::string& target,
                const std::string& body = "") {
    return handler_.handle_request(MakeRequest(method, target, body));
  }

  std::shared_ptr<FakeCrudStore> store_ = std::make_shared<FakeCrudStore>();
  CrudHandler handler_{store_, "/api"};
};

}  // namespace

// Create

TEST_F(CrudHandlerTest, PostReturnsCreatedWithId) {
  Response response = Send(http::verb::post, "/api/Shoes", "{\"size\": 10}");

  EXPECT_EQ(response.result(), http::status::created);
  EXPECT_EQ(response.body(), "{\"id\": 1}");
  EXPECT_EQ(response[http::field::content_type], "application/json");
  EXPECT_EQ(store_->Read("Shoes", 1).value_or(""), "{\"size\": 10}");
}

TEST_F(CrudHandlerTest, PostAssignsIncreasingIds) {
  EXPECT_EQ(Send(http::verb::post, "/api/Shoes", "{}").body(), "{\"id\": 1}");
  EXPECT_EQ(Send(http::verb::post, "/api/Shoes", "{}").body(), "{\"id\": 2}");
  EXPECT_EQ(Send(http::verb::post, "/api/Shoes", "{}").body(), "{\"id\": 3}");
}

TEST_F(CrudHandlerTest, PostReusesLowestFreeId) {
  store_->Put("Shoes", 1, "{}");
  store_->Put("Shoes", 3, "{}");

  EXPECT_EQ(Send(http::verb::post, "/api/Shoes", "{}").body(), "{\"id\": 2}");
}

TEST_F(CrudHandlerTest, PostAcceptsAnyJsonValue) {
  EXPECT_EQ(Send(http::verb::post, "/api/Shoes", "[1, 2]").result(),
            http::status::created);
  EXPECT_EQ(Send(http::verb::post, "/api/Shoes", "\"text\"").result(),
            http::status::created);
  EXPECT_EQ(Send(http::verb::post, "/api/Shoes", "42").result(),
            http::status::created);
}

// Retrieve

TEST_F(CrudHandlerTest, GetReturnsStoredJson) {
  store_->Put("Shoes", 1, "{\"size\": 10}");

  Response response = Send(http::verb::get, "/api/Shoes/1");

  EXPECT_EQ(response.result(), http::status::ok);
  EXPECT_EQ(response.body(), "{\"size\": 10}");
  EXPECT_EQ(response[http::field::content_type], "application/json");
}

TEST_F(CrudHandlerTest, GetMissingRecordReturnsNotFound) {
  Response response = Send(http::verb::get, "/api/Shoes/1");

  EXPECT_EQ(response.result(), http::status::not_found);
  EXPECT_EQ(response.body(), "{\"error\": \"not found\"}");
}

TEST_F(CrudHandlerTest, GetIgnoresQueryString) {
  store_->Put("Shoes", 1, "{}");

  EXPECT_EQ(Send(http::verb::get, "/api/Shoes/1?verbose=1").result(),
            http::status::ok);
}

TEST_F(CrudHandlerTest, PercentEncodedPathIsDecoded) {
  Send(http::verb::post, "/api/Running%20Shoes", "{\"size\": 10}");

  EXPECT_EQ(store_->Read("Running Shoes", 1).value_or(""), "{\"size\": 10}");
  EXPECT_EQ(Send(http::verb::get, "/api/Running%20Shoes/%31").body(),
            "{\"size\": 10}");
}

// Update

TEST_F(CrudHandlerTest, PutExistingRecordReplacesIt) {
  store_->Put("Shoes", 1, "{\"size\": 10}");

  Response response = Send(http::verb::put, "/api/Shoes/1", "{\"size\": 11}");

  EXPECT_EQ(response.result(), http::status::ok);
  EXPECT_EQ(response.body(), "{\"id\": 1}");
  EXPECT_EQ(store_->Read("Shoes", 1).value_or(""), "{\"size\": 11}");
}

TEST_F(CrudHandlerTest, PutNewIdCreatesRecord) {
  Response response = Send(http::verb::put, "/api/Shoes/7", "{\"size\": 9}");

  EXPECT_EQ(response.result(), http::status::created);
  EXPECT_EQ(response.body(), "{\"id\": 7}");
  EXPECT_EQ(store_->Read("Shoes", 7).value_or(""), "{\"size\": 9}");
}

// Delete

TEST_F(CrudHandlerTest, DeleteRemovesRecord) {
  store_->Put("Shoes", 1, "{}");

  Response response = Send(http::verb::delete_, "/api/Shoes/1");

  EXPECT_EQ(response.result(), http::status::no_content);
  EXPECT_TRUE(response.body().empty());
  EXPECT_EQ(Send(http::verb::get, "/api/Shoes/1").result(),
            http::status::not_found);
}

TEST_F(CrudHandlerTest, DeleteMissingRecordReturnsNotFound) {
  EXPECT_EQ(Send(http::verb::delete_, "/api/Shoes/1").result(),
            http::status::not_found);
}

// List

TEST_F(CrudHandlerTest, ListUnknownEntityReturnsEmptyArray) {
  Response response = Send(http::verb::get, "/api/Shoes");

  EXPECT_EQ(response.result(), http::status::ok);
  EXPECT_EQ(response.body(), "[]");
}

TEST_F(CrudHandlerTest, ListReturnsSortedIds) {
  store_->Put("Shoes", 3, "{}");
  store_->Put("Shoes", 1, "{}");
  store_->Put("Shoes", 2, "{}");

  EXPECT_EQ(Send(http::verb::get, "/api/Shoes").body(), "[1, 2, 3]");
}

TEST_F(CrudHandlerTest, EntitiesHaveSeparateIdSpaces) {
  Send(http::verb::post, "/api/Shoes", "{\"kind\": \"shoe\"}");
  Send(http::verb::post, "/api/Books", "{\"kind\": \"book\"}");

  EXPECT_EQ(Send(http::verb::get, "/api/Shoes/1").body(),
            "{\"kind\": \"shoe\"}");
  EXPECT_EQ(Send(http::verb::get, "/api/Books/1").body(),
            "{\"kind\": \"book\"}");
  EXPECT_EQ(Send(http::verb::get, "/api/Shoes").body(), "[1]");
  EXPECT_EQ(Send(http::verb::get, "/api/Books").body(), "[1]");
}

// Bad requests

TEST_F(CrudHandlerTest, PostInvalidJsonReturnsBadRequest) {
  for (const std::string body : {"{not json", "", "{\"a\": 1"}) {
    Response response = Send(http::verb::post, "/api/Shoes", body);
    EXPECT_EQ(response.result(), http::status::bad_request) << body;
    EXPECT_EQ(response.body(), "{\"error\": \"body is not valid JSON\"}");
  }
  EXPECT_TRUE(store_->List("Shoes").empty());
}

TEST_F(CrudHandlerTest, PutInvalidJsonReturnsBadRequestAndKeepsRecord) {
  store_->Put("Shoes", 1, "{\"size\": 10}");

  EXPECT_EQ(Send(http::verb::put, "/api/Shoes/1", "{not json").result(),
            http::status::bad_request);
  EXPECT_EQ(store_->Read("Shoes", 1).value_or(""), "{\"size\": 10}");
}

TEST_F(CrudHandlerTest, InvalidIdReturnsBadRequest) {
  // 18446744073709551616 is one more than the largest 64-bit ID.
  for (const std::string id :
       {"0", "-1", "abc", "1.5", "1a", "18446744073709551616"}) {
    Response response = Send(http::verb::get, "/api/Shoes/" + id);
    EXPECT_EQ(response.result(), http::status::bad_request) << id;
    EXPECT_EQ(response.body(),
              "{\"error\": \"id must be a positive integer\"}");
  }
}

TEST_F(CrudHandlerTest, LargestIdIsAccepted) {
  EXPECT_EQ(Send(http::verb::get, "/api/Shoes/18446744073709551615").result(),
            http::status::not_found);
}

TEST_F(CrudHandlerTest, MalformedPathReturnsBadRequest) {
  for (const std::string target :
       {"/api", "/api/", "/api/Shoes/", "/api//1", "/api/Shoes/1/extra"}) {
    Response response = Send(http::verb::get, target);
    EXPECT_EQ(response.result(), http::status::bad_request) << target;
    EXPECT_EQ(response.body(),
              "{\"error\": \"expected /<entity> or /<entity>/<id>\"}");
  }
}

TEST_F(CrudHandlerTest, MalformedPercentEscapeReturnsBadRequest) {
  for (const std::string target :
       {"/api/Shoes%zz", "/api/Shoes%2", "/api/Shoes/1%"}) {
    Response response = Send(http::verb::get, target);
    EXPECT_EQ(response.result(), http::status::bad_request) << target;
    EXPECT_EQ(response.body(), "{\"error\": \"invalid percent-encoding\"}");
  }
}

TEST_F(CrudHandlerTest, OtherPrefixReturnsNotFound) {
  // The router matches literal prefixes, so /api2 can reach this handler.
  EXPECT_EQ(Send(http::verb::get, "/api2/Shoes").result(),
            http::status::not_found);
}

// Unsupported methods

TEST_F(CrudHandlerTest, UnsupportedMethodOnEntityReturnsMethodNotAllowed) {
  for (http::verb method :
       {http::verb::put, http::verb::delete_, http::verb::patch}) {
    Response response = Send(method, "/api/Shoes", "{}");
    EXPECT_EQ(response.result(), http::status::method_not_allowed);
    EXPECT_EQ(response[http::field::allow], "GET, POST");
  }
}

TEST_F(CrudHandlerTest, UnsupportedMethodOnRecordReturnsMethodNotAllowed) {
  for (http::verb method : {http::verb::post, http::verb::patch}) {
    Response response = Send(method, "/api/Shoes/1", "{}");
    EXPECT_EQ(response.result(), http::status::method_not_allowed);
    EXPECT_EQ(response[http::field::allow], "GET, PUT, DELETE");
  }
}

TEST_F(CrudHandlerTest, ResponseMatchesRequestVersionAndLength) {
  Request request = MakeRequest(http::verb::get, "/api/Shoes");
  request.version(10);

  Response response = handler_.handle_request(request);

  EXPECT_EQ(response.version(), 10u);
  EXPECT_EQ(response[http::field::content_length],
            std::to_string(response.body().size()));
}

// Store errors

TEST(CrudHandlerStoreErrorTest, InvalidEntityReturnsBadRequest) {
  CrudHandler handler(std::make_shared<ThrowingCrudStore>(true), "/api");

  Response response = handler.handle_request(MakeRequest(http::verb::get,
                                                         "/api/Shoes"));

  EXPECT_EQ(response.result(), http::status::bad_request);
  EXPECT_EQ(response.body(), "{\"error\": \"invalid entity name\"}");
}

TEST(CrudHandlerStoreErrorTest, StoreFailureReturnsInternalServerError) {
  CrudHandler handler(std::make_shared<ThrowingCrudStore>(false), "/api");

  for (const Request& request :
       {MakeRequest(http::verb::get, "/api/Shoes"),
        MakeRequest(http::verb::post, "/api/Shoes", "{}"),
        MakeRequest(http::verb::get, "/api/Shoes/1"),
        MakeRequest(http::verb::put, "/api/Shoes/1", "{}"),
        MakeRequest(http::verb::delete_, "/api/Shoes/1")}) {
    Response response = handler.handle_request(request);
    EXPECT_EQ(response.result(), http::status::internal_server_error)
        << request.method_string();
    EXPECT_EQ(response.body(), "{\"error\": \"storage error\"}");
  }
}

TEST(CrudHandlerPrefixTest, RootPrefixServesEntitiesAtTopLevel) {
  // The factory passes an empty prefix when the handler is mounted at "/".
  CrudHandler handler(std::make_shared<FakeCrudStore>(), "");

  Response created = handler.handle_request(
      MakeRequest(http::verb::post, "/Shoes", "{}"));
  Response listed = handler.handle_request(
      MakeRequest(http::verb::get, "/Shoes"));

  EXPECT_EQ(created.result(), http::status::created);
  EXPECT_EQ(listed.body(), "[1]");
}
