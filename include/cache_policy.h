#ifndef CACHE_POLICY_H
#define CACHE_POLICY_H

#include <chrono>

#include "http_types.h"

struct RequestCacheDecision {
  bool allow_lookup;
  bool allow_store;
  bool allow_upstream;
  bool reject_request;
};

struct ResponseCacheDecision {
  bool cacheable;
  std::chrono::seconds ttl;
};

class CachePolicy {
 public:
  static RequestCacheDecision EvaluateRequest(
      const Request& request);

  static ResponseCacheDecision EvaluateResponse(
      const Response& response);
};

#endif  // CACHE_POLICY_H