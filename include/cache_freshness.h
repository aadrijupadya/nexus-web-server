#ifndef CACHE_FRESHNESS_H
#define CACHE_FRESHNESS_H

#include <chrono>

#include "cache_store.h"

struct FreshnessDecision {
  bool fresh;
  std::chrono::seconds initial_age;
  std::chrono::steady_clock::time_point expires_at;
};

class CacheFreshness {
 public:
  using Clock = std::chrono::steady_clock;
  using WallClock = std::chrono::system_clock;

  static FreshnessDecision Evaluate(
      const Response& response,
      std::chrono::seconds ttl,
      Clock::time_point request_time,
      Clock::time_point response_time,
      WallClock::time_point response_wall_time);

  static std::chrono::seconds CurrentAge(
      const ResponseSnapshot& snapshot,
      Clock::time_point now);

  static Response BuildCachedResponse(
      const ResponseSnapshot& snapshot,
      Clock::time_point now);
};

#endif  // CACHE_FRESHNESS_H