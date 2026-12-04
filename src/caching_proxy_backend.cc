#include "caching_proxy_backend.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <utility>

#include "cache_policy.h"
#include "proxy_http_headers.h"

namespace {

Response EmptyResponse(http::status status, unsigned version) {
  Response response{status, version};
  response.prepare_payload();
  return response;
}

class FetchRegistration {
 public:
  FetchRegistration(CacheStore& cache, const std::string& key, bool enabled)
      : cache_(cache), key_(key),
        sequence_(enabled ? cache.BeginFetch(key) : 0) {}

  FetchRegistration(const FetchRegistration&) = delete;
  FetchRegistration& operator=(const FetchRegistration&) = delete;

  ~FetchRegistration() {
    if (sequence_) cache_.CancelFetch(key_, sequence_);
  }

  void Commit(ResponseSnapshot snapshot) {
    cache_.CommitFetch(key_, sequence_, std::move(snapshot));
    sequence_ = 0;
  }

  void Invalidate() {
    cache_.InvalidateFetch(key_, sequence_);
    sequence_ = 0;
  }

 private:
  CacheStore& cache_;
  const std::string key_;
  CacheStore::Sequence sequence_;
};

class OriginPermit {
 public:
  OriginPermit(std::atomic<std::size_t>& active, std::size_t limit)
      : active_(active), acquired_(false) {
    auto count = active_.load(std::memory_order_relaxed);
    while (count < limit) {
      if (active_.compare_exchange_weak(count, count + 1,
                                        std::memory_order_relaxed)) {
        acquired_ = true;
        break;
      }
    }
  }

  ~OriginPermit() {
    if (acquired_) active_.fetch_sub(1, std::memory_order_relaxed);
  }

  explicit operator bool() const { return acquired_; }

 private:
  std::atomic<std::size_t>& active_;
  bool acquired_;
};

class Backend {
 public:
  Backend(const CachingProxyConfig& config, ProxyOriginFetch fetch,
          std::function<CacheFreshness::Clock::time_point()> now,
          std::function<CacheFreshness::WallClock::time_point()> wall_now)
      : enabled_(config.cache_max_bytes != 0),
        limit_(config.max_inflight),
        cache_(config.cache_max_bytes, config.cache_max_entries,
               config.cache_max_object_bytes),
        fetch_(std::move(fetch)),
        now_(std::move(now)),
        wall_now_(std::move(wall_now)) {}

  Response Serve(const Request& request) {
    const auto decision = CachePolicy::EvaluateRequest(request);
    if (decision.reject_request) {
      return EmptyResponse(http::status::forbidden, request.version());
    }

    const std::string key(request.target());
    const auto lookup_time = now_();
    if (enabled_ && decision.allow_lookup) {
      if (auto snapshot = cache_.Get(key, lookup_time)) {
        auto response = CacheFreshness::BuildCachedResponse(*snapshot, lookup_time);
        response.version(request.version());
        return response;
      }
    }
    if (!decision.allow_upstream) {
      return EmptyResponse(http::status::gateway_timeout, request.version());
    }

    OriginPermit permit(active_, limit_);
    if (!permit) {
      return EmptyResponse(http::status::service_unavailable, request.version());
    }

    const bool can_store = enabled_ && decision.allow_store;
    FetchRegistration registration(cache_, key, can_store);
    const auto request_time = now_();
    auto result = fetch_(request);
    const auto response_time = now_();
    if (result.error) {
      return EmptyResponse(*result.error, request.version());
    }

    auto& response = result.response;
    const auto policy = CachePolicy::EvaluateResponse(response);
    RemoveHopByHopHeaders(response.base());
    response.version(request.version());
    response.prepare_payload();
    if (can_store) {
      const auto freshness = CacheFreshness::Evaluate(
          response, policy.ttl, request_time, response_time, wall_now_());
      if (policy.cacheable && freshness.fresh) {
        registration.Commit(ResponseSnapshot{response, response_time,
                                             freshness.expires_at,
                                             freshness.initial_age});
      } else {
        registration.Invalidate();
      }
    }
    return std::move(response);
  }

 private:
  const bool enabled_;
  const std::size_t limit_;
  CacheStore cache_;
  const ProxyOriginFetch fetch_;
  const std::function<CacheFreshness::Clock::time_point()> now_;
  const std::function<CacheFreshness::WallClock::time_point()> wall_now_;
  std::atomic<std::size_t> active_{0};
};

}  // namespace

CachingProxyHandler::Forward MakeCachingProxyBackend(
    const CachingProxyConfig& config, ProxyOriginFetch fetch,
    std::function<CacheFreshness::Clock::time_point()> now,
    std::function<CacheFreshness::WallClock::time_point()> wall_now) {
  auto backend = std::make_shared<Backend>(config, std::move(fetch),
                                          std::move(now), std::move(wall_now));
  return [backend](const Request& request) { return backend->Serve(request); };
}
