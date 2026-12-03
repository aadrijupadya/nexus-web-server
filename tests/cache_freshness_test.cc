#include "cache_freshness.h"

#include <chrono>

#include "gtest/gtest.h"

namespace {

using Seconds = std::chrono::seconds;
using Milliseconds = std::chrono::milliseconds;
using Clock = CacheFreshness::Clock;
using WallClock = CacheFreshness::WallClock;

Response MakeResponse() {
  Response response;
  response.result(http::status::ok);
  response.version(11);
  response.body() = "example response";
  return response;
}

class CacheFreshnessTest : public ::testing::Test {
 protected:
  Clock::time_point now_{Seconds(100)};
  WallClock::time_point wall_now_{Seconds(1700000000)};

  FreshnessDecision Evaluate(
      const Response& response,
      Seconds ttl = Seconds(60),
      Milliseconds delay = Milliseconds(0)) {
    return CacheFreshness::Evaluate(
        response, ttl, now_ - delay, now_, wall_now_);
  }

  ResponseSnapshot MakeSnapshot() {
    ResponseSnapshot snapshot;
    snapshot.response = MakeResponse();
    snapshot.stored_at = now_;
    snapshot.expires_at = now_ + Seconds(40);
    snapshot.initial_age = Seconds(20);
    return snapshot;
  }
};

}  // namespace

TEST_F(CacheFreshnessTest, MissingAgeAndDate) {
  const auto decision = Evaluate(MakeResponse());

  EXPECT_TRUE(decision.fresh);
  EXPECT_EQ(decision.initial_age, Seconds(0));
  EXPECT_EQ(decision.expires_at, now_ + Seconds(60));
}

TEST_F(CacheFreshnessTest, ExistingAgeReducesLifetime) {
  auto response = MakeResponse();
  response.set(http::field::age, "20");

  const auto decision = Evaluate(response);

  EXPECT_TRUE(decision.fresh);
  EXPECT_EQ(decision.initial_age, Seconds(20));
  EXPECT_EQ(decision.expires_at, now_ + Seconds(40));
}

TEST_F(CacheFreshnessTest, ResponseDelayIncreasesAge) {
  auto response = MakeResponse();
  response.set(http::field::age, "20");

  const auto decision =
      Evaluate(response, Seconds(60), Milliseconds(2000));

  EXPECT_TRUE(decision.fresh);
  EXPECT_EQ(decision.initial_age, Seconds(22));
  EXPECT_EQ(decision.expires_at, now_ + Seconds(38));
}

TEST_F(CacheFreshnessTest, ApparentAgeDominates) {
  auto response = MakeResponse();
  response.set(http::field::age, "5");
  response.set(http::field::date,
               "Tue, 14 Nov 2023 22:12:50 GMT");

  const auto decision =
      Evaluate(response, Seconds(60), Milliseconds(2000));

  EXPECT_TRUE(decision.fresh);
  EXPECT_EQ(decision.initial_age, Seconds(30));
  EXPECT_EQ(decision.expires_at, now_ + Seconds(30));
}

TEST_F(CacheFreshnessTest, CorrectedAgeDominates) {
  auto response = MakeResponse();
  response.set(http::field::age, "20");
  response.set(http::field::date,
               "Tue, 14 Nov 2023 22:13:10 GMT");

  const auto decision =
      Evaluate(response, Seconds(60), Milliseconds(2000));

  EXPECT_TRUE(decision.fresh);
  EXPECT_EQ(decision.initial_age, Seconds(22));
  EXPECT_EQ(decision.expires_at, now_ + Seconds(38));
}

TEST_F(CacheFreshnessTest, FutureDateClampedToZero) {
  auto response = MakeResponse();
  response.set(http::field::date,
               "Tue, 14 Nov 2023 22:14:20 GMT");

  const auto decision = Evaluate(response);

  EXPECT_TRUE(decision.fresh);
  EXPECT_EQ(decision.initial_age, Seconds(0));
}

TEST_F(CacheFreshnessTest, StaleResponsesAreRejected) {
  const char* ages[] = {"60", "61", "100", "2147483647"};

  for (const char* age : ages) {
    SCOPED_TRACE(age);

    auto response = MakeResponse();
    response.set(http::field::age, age);

    EXPECT_FALSE(Evaluate(response).fresh);
  }
}

TEST_F(CacheFreshnessTest, InvalidTtlIsRejected) {
  EXPECT_FALSE(Evaluate(MakeResponse(), Seconds(0)).fresh);
  EXPECT_FALSE(Evaluate(MakeResponse(), Seconds(-1)).fresh);
}

TEST_F(CacheFreshnessTest, InvalidAgeHeadersAreRejected) {
  const char* ages[] = {
      "",
      "-1",
      "abc",
      "1.5",
      "20abc",
      "+20",
      "2147483648",
      "999999999999999999999999"
  };

  for (const char* age : ages) {
    SCOPED_TRACE(age);

    auto response = MakeResponse();
    response.set(http::field::age, age);

    EXPECT_FALSE(Evaluate(response).fresh);
  }
}

TEST_F(CacheFreshnessTest, InvalidDateHeadersAreRejected) {
  const char* dates[] = {
      "",
      "invalid",
      "Tue, 30 Feb 2023 22:13:20 GMT",
      "Mon, 14 Nov 2023 22:13:20 GMT",
      "Tue, 14 Nov 2023 22:13:20 PST",
      "Tue, 14 Nov 2023 22:13:20 GMT extra"
  };

  for (const char* date : dates) {
    SCOPED_TRACE(date);

    auto response = MakeResponse();
    response.set(http::field::date, date);

    EXPECT_FALSE(Evaluate(response).fresh);
  }
}

TEST_F(CacheFreshnessTest, DuplicateAgeHeadersAreRejected) {
  auto response = MakeResponse();
  response.insert(http::field::age, "10");
  response.insert(http::field::age, "20");

  EXPECT_FALSE(Evaluate(response).fresh);
}

TEST_F(CacheFreshnessTest, DuplicateDateHeadersAreRejected) {
  auto response = MakeResponse();
  response.insert(http::field::date,
                  "Tue, 14 Nov 2023 22:13:20 GMT");
  response.insert(http::field::date,
                  "Tue, 14 Nov 2023 22:13:20 GMT");

  EXPECT_FALSE(Evaluate(response).fresh);
}

TEST_F(CacheFreshnessTest, FractionalAgeRoundsUp) {
  const auto decision =
      Evaluate(MakeResponse(), Seconds(60), Milliseconds(1500));

  EXPECT_TRUE(decision.fresh);
  EXPECT_EQ(decision.initial_age, Seconds(2));
  EXPECT_EQ(decision.expires_at, now_ + Seconds(58));
}

TEST_F(CacheFreshnessTest, InvalidTimingIsRejected) {
  const auto decision = CacheFreshness::Evaluate(
      MakeResponse(), Seconds(60),
      now_ + Seconds(1), now_, wall_now_);

  EXPECT_FALSE(decision.fresh);
}

TEST_F(CacheFreshnessTest, CurrentAgeIncludesResidentTime) {
  const auto snapshot = MakeSnapshot();

  EXPECT_EQ(CacheFreshness::CurrentAge(snapshot, now_),
            Seconds(20));

  EXPECT_EQ(CacheFreshness::CurrentAge(
                snapshot, now_ + Seconds(10)),
            Seconds(30));
}

TEST_F(CacheFreshnessTest, CurrentAgeDoesNotOverflow) {
  auto snapshot = MakeSnapshot();
  snapshot.initial_age = Seconds(2147483647);

  EXPECT_EQ(CacheFreshness::CurrentAge(
                snapshot, now_ + Seconds(100)),
            Seconds(2147483647));
}

TEST_F(CacheFreshnessTest, CachedResponseUpdatesAge) {
  auto snapshot = MakeSnapshot();
  snapshot.response.set(http::field::age, "20");

  const auto response = CacheFreshness::BuildCachedResponse(
      snapshot, now_ + Seconds(10));

  EXPECT_EQ(response[http::field::age], "30");
  EXPECT_EQ(response.body(), snapshot.response.body());
  EXPECT_EQ(response.result(), snapshot.response.result());

  // The original cached response remains unchanged.
  EXPECT_EQ(snapshot.response[http::field::age], "20");
}

TEST_F(CacheFreshnessTest, CacheStoreExpirationBoundary) {
  CacheStore store(4096, 10, 1024);

  auto response = MakeResponse();
  const auto decision = Evaluate(response, Seconds(10));

  ASSERT_TRUE(decision.fresh);

  ResponseSnapshot snapshot;
  snapshot.response = response;
  snapshot.stored_at = now_;
  snapshot.expires_at = decision.expires_at;
  snapshot.initial_age = decision.initial_age;

  ASSERT_TRUE(store.Put("A", snapshot));

  const auto hit = store.Get("A", now_ + Seconds(9));

  ASSERT_TRUE(hit);

  const auto cached = CacheFreshness::BuildCachedResponse(
      *hit, now_ + Seconds(9));

  EXPECT_EQ(cached[http::field::age], "9");

  EXPECT_FALSE(store.Get("A", now_ + Seconds(10)));
  EXPECT_EQ(store.Size(), 0u);
}