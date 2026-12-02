#include "cache_policy.h"

#include <cstdint>
#include <string>

#include "gtest/gtest.h"

namespace {

Request MakeRequest(const std::string& cache_control = "") {
  Request request;
  request.method(http::verb::get);
  request.target("/products");
  request.version(11);

  if (!cache_control.empty()) {
    request.set(http::field::cache_control, cache_control);
  }

  return request;
}

Response MakeResponse(const std::string& cache_control = "") {
  Response response;
  response.result(http::status::ok);
  response.version(11);
  response.body() = "example response";

  if (!cache_control.empty()) {
    response.set(http::field::cache_control, cache_control);
  }

  return response;
}

void ExpectRequestDecision(
    const RequestCacheDecision& actual,
    const RequestCacheDecision& expected) {
  EXPECT_EQ(actual.allow_lookup, expected.allow_lookup);
  EXPECT_EQ(actual.allow_store, expected.allow_store);
  EXPECT_EQ(actual.allow_upstream, expected.allow_upstream);
  EXPECT_EQ(actual.reject_request, expected.reject_request);
}

}  // namespace

TEST(CachePolicyTest, RequestCacheControlRules) {
  struct TestCase {
    const char* header;
    RequestCacheDecision expected;
  };

  const TestCase cases[] = {
      {"", {true, true, true, false}},
      {"no-cache", {false, true, true, false}},
      {"max-age=0", {false, true, true, false}},
      {"max-age=60", {false, true, true, false}},
      {"no-store", {false, false, true, false}},
      {"only-if-cached", {true, false, false, false}},
      {"no-cache, only-if-cached",
       {false, false, false, false}},
      {"no-store, only-if-cached",
       {false, false, false, false}},
      {"NO-CACHE", {false, true, true, false}},
      {"max-age=abc", {false, false, true, false}},
      {"max-age=-1", {false, false, true, false}},
      {"max-age=10, max-age=20",
       {false, false, true, false}},
      {"min-fresh=30", {false, false, true, false}},
      {"max-stale=30", {false, false, true, false}},
  };

  for (const auto& test : cases) {
    SCOPED_TRACE(test.header);

    ExpectRequestDecision(
        CachePolicy::EvaluateRequest(MakeRequest(test.header)),
        test.expected);
  }
}

TEST(CachePolicyTest, CredentialRequestsAreRejected) {
  const http::field headers[] = {
      http::field::authorization,
      http::field::cookie,
  };

  for (const auto header : headers) {
    auto request = MakeRequest();
    request.set(header, "example");

    ExpectRequestDecision(
        CachePolicy::EvaluateRequest(request),
        {false, false, false, true});
  }
}

TEST(CachePolicyTest, RangeAndConditionalRequestsBypassCache) {
  const http::field headers[] = {
      http::field::range,
      http::field::if_match,
      http::field::if_none_match,
      http::field::if_modified_since,
      http::field::if_unmodified_since,
      http::field::if_range,
  };

  for (const auto header : headers) {
    auto request = MakeRequest();
    request.set(header, "example");

    ExpectRequestDecision(
        CachePolicy::EvaluateRequest(request),
        {false, false, true, false});
  }
}

TEST(CachePolicyTest, NonGetRequestsBypassCache) {
  auto request = MakeRequest();
  request.method(http::verb::post);

  ExpectRequestDecision(
      CachePolicy::EvaluateRequest(request),
      {false, false, true, false});
}

TEST(CachePolicyTest, GetWithBodyBypassesCache) {
  auto request = MakeRequest();
  request.body() = "unexpected body";

  ExpectRequestDecision(
      CachePolicy::EvaluateRequest(request),
      {false, false, true, false});
}

TEST(CachePolicyTest, LegacyPragmaBypassesLookup) {
  auto request = MakeRequest();
  request.set(http::field::pragma, "no-cache");

  ExpectRequestDecision(
      CachePolicy::EvaluateRequest(request),
      {false, true, true, false});
}

TEST(CachePolicyTest, ResponseCacheControlRules) {
  struct TestCase {
    const char* header;
    bool cacheable;
    int64_t ttl;
  };

  const TestCase cases[] = {
      {"public, max-age=60", true, 60},
      {"max-age=60", true, 60},
      {"s-maxage=120", true, 120},
      {"max-age=60, s-maxage=120", true, 120},
      {"max-age=0, s-maxage=120", true, 120},
      {"max-age=60, s-maxage=0", false, 0},
      {"PUBLIC, MAX-AGE=60", true, 60},
      {" public , max-age = 60 ", true, 60},
      {"max-age=\"60\"", true, 60},
      {"max-age=60, must-revalidate", true, 60},
      {"max-age=60, proxy-revalidate", true, 60},
      {"max-age=2147483647", true, 2147483647},
      {"", false, 0},
      {"public", false, 0},
      {"max-age=0", false, 0},
      {"max-age=-1", false, 0},
      {"max-age=abc", false, 0},
      {"max-age=60abc", false, 0},
      {"max-age=1.5", false, 0},
      {"max-age=+60", false, 0},
      {"max-age=", false, 0},
      {"max-age=2147483648", false, 0},
      {"max-age=999999999999999999999999", false, 0},
      {"max-age=60, max-age=3600", false, 0},
      {"max-age=60, max-age=60", false, 0},
      {"max-age=60, s-maxage=invalid", false, 0},
      {"public, max-age=60, no-store", false, 0},
      {"public, max-age=60, private", false, 0},
      {"max-age=60, no-cache", false, 0},
      {"max-age=60, private=\"foo,bar\"", false, 0},
      {"max-age=60, unknown-directive", false, 0},
      {"max-age=\"60", false, 0},
  };

  for (const auto& test : cases) {
    SCOPED_TRACE(test.header);

    const auto decision = CachePolicy::EvaluateResponse(
        MakeResponse(test.header));

    EXPECT_EQ(decision.cacheable, test.cacheable);
    EXPECT_EQ(decision.ttl.count(), test.ttl);
  }
}

TEST(CachePolicyTest, NonOkResponsesAreNotCached) {
  const http::status statuses[] = {
      http::status::partial_content,
      http::status::not_modified,
      http::status::not_found,
      http::status::internal_server_error,
  };

  for (const auto status : statuses) {
    auto response = MakeResponse("max-age=60");
    response.result(status);

    const auto decision =
        CachePolicy::EvaluateResponse(response);

    EXPECT_FALSE(decision.cacheable);
    EXPECT_EQ(decision.ttl.count(), 0);
  }
}

TEST(CachePolicyTest, RestrictedResponseHeadersPreventCaching) {
  const http::field headers[] = {
      http::field::set_cookie,
      http::field::vary,
      http::field::content_range,
  };

  for (const auto header : headers) {
    auto response = MakeResponse("max-age=60");
    response.set(header, "example");

    EXPECT_FALSE(
        CachePolicy::EvaluateResponse(response).cacheable);
  }
}

TEST(CachePolicyTest, MultipleCacheControlHeaders) {
  auto response = MakeResponse("public, max-age=60");
  response.insert(http::field::cache_control, "s-maxage=120");

  const auto decision = CachePolicy::EvaluateResponse(response);

  EXPECT_TRUE(decision.cacheable);
  EXPECT_EQ(decision.ttl.count(), 120);
}

TEST(CachePolicyTest, RestrictionsAcrossMultipleHeaders) {
  auto response = MakeResponse("max-age=60");
  response.insert(http::field::cache_control, "no-store");

  EXPECT_FALSE(
      CachePolicy::EvaluateResponse(response).cacheable);
}

TEST(CachePolicyTest, DuplicateDirectivesAcrossHeaders) {
  auto response = MakeResponse("max-age=60");
  response.insert(http::field::cache_control, "max-age=120");

  EXPECT_FALSE(
      CachePolicy::EvaluateResponse(response).cacheable);
}

TEST(CachePolicyTest, RequestRestrictionsAccumulateAcrossHeaders) {
  auto request = MakeRequest("no-cache");
  request.insert(http::field::cache_control, "only-if-cached");

  ExpectRequestDecision(
      CachePolicy::EvaluateRequest(request),
      {false, false, false, false});
}