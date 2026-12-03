#include "cache_freshness.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <string>

namespace {

using Seconds = std::chrono::seconds;
using FloatingSeconds = std::chrono::duration<long double>;
using WallClock = CacheFreshness::WallClock;

constexpr int64_t kMaxAgeSeconds = 2147483647;

// Parse Age without accepting negative values or overflowing.
bool ParseAge(const Response& response, Seconds& age) {
  age = Seconds(0);

  if (response.count(http::field::age) == 0) {
    return true;
  }

  if (response.count(http::field::age) != 1) {
    return false;
  }

  const auto value = response[http::field::age];

  if (value.empty()) return false;

  int64_t seconds = 0;

  for (char c : value) {
    if (c < '0' || c > '9') return false;

    const int digit = c - '0';

    if (seconds > (kMaxAgeSeconds - digit) / 10) {
      return false;
    }

    seconds = seconds * 10 + digit;
  }

  age = Seconds(seconds);
  return true;
}

// Parse the standard HTTP date format in UTC.
bool ParseDate(const Response& response,
               WallClock::time_point response_time,
               long double& date_seconds) {
  date_seconds =
      FloatingSeconds(response_time.time_since_epoch()).count();

  if (response.count(http::field::date) == 0) {
    return true;
  }

  if (response.count(http::field::date) != 1) {
    return false;
  }

  const auto header = response[http::field::date];
  const std::string value(header.data(), header.size());

  std::tm parsed{};

  const char* end = strptime(
      value.c_str(), "%a, %d %b %Y %H:%M:%S GMT", &parsed);

  if (end == nullptr || *end != '\0') {
    return false;
  }

  const std::time_t timestamp = timegm(&parsed);

  // Reject invalid dates that timegm might normalize.
  std::tm normalized{};

  if (gmtime_r(&timestamp, &normalized) == nullptr) {
    return false;
  }

  char formatted[64];

  if (std::strftime(
          formatted, sizeof(formatted),
          "%a, %d %b %Y %H:%M:%S GMT",
          &normalized) == 0) {
    return false;
  }

  if (value != formatted) {
    return false;
  }

  date_seconds = static_cast<long double>(timestamp);
  return true;
}

// Bound age calculations and round upward conservatively.
Seconds RoundAge(long double age) {
  if (age <= 0) return Seconds(0);

  if (age >= kMaxAgeSeconds) {
    return Seconds(kMaxAgeSeconds);
  }

  return Seconds(static_cast<int64_t>(std::ceil(age)));
}

}  // namespace

FreshnessDecision CacheFreshness::Evaluate(
    const Response& response,
    Seconds ttl,
    Clock::time_point request_time,
    Clock::time_point response_time,
    WallClock::time_point response_wall_time) {
  FreshnessDecision decision{
      false, Seconds(0), response_time};

  if (ttl.count() <= 0 ||
      ttl.count() > kMaxAgeSeconds ||
      response_time < request_time) {
    return decision;
  }

  Seconds age_header{0};
  long double date_seconds = 0;

  if (!ParseAge(response, age_header) ||
      !ParseDate(response, response_wall_time, date_seconds)) {
    return decision;
  }

  const long double wall_seconds =
      FloatingSeconds(
          response_wall_time.time_since_epoch()).count();

  const long double apparent_age =
      std::max(0.0L, wall_seconds - date_seconds);

  const long double response_delay =
      FloatingSeconds(response_time.time_since_epoch()).count() -
      FloatingSeconds(request_time.time_since_epoch()).count();

  const long double corrected_age =
      age_header.count() + response_delay;

  decision.initial_age =
      RoundAge(std::max(apparent_age, corrected_age));

  if (decision.initial_age >= ttl) {
    return decision;
  }

  const Seconds remaining = ttl - decision.initial_age;

  const auto duration =
      std::chrono::duration_cast<Clock::duration>(remaining);

  if (response_time > Clock::time_point::max() - duration) {
    return decision;
  }

  decision.expires_at = response_time + duration;
  decision.fresh = true;

  return decision;
}

Seconds CacheFreshness::CurrentAge(
    const ResponseSnapshot& snapshot,
    Clock::time_point now) {
  const long double resident_time = std::max(
      0.0L,
      FloatingSeconds(now.time_since_epoch()).count() -
      FloatingSeconds(
          snapshot.stored_at.time_since_epoch()).count());

  return RoundAge(
      snapshot.initial_age.count() + resident_time);
}

Response CacheFreshness::BuildCachedResponse(
    const ResponseSnapshot& snapshot,
    Clock::time_point now) {
  Response response = snapshot.response;

  response.set(
      http::field::age,
      std::to_string(CurrentAge(snapshot, now).count()));

  return response;
}