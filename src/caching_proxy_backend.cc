#include "caching_proxy_backend.h"

#include <boost/log/trivial.hpp>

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

  void Commit(ResponseSnapshot snapshot, std::size_t& evictions) {
    cache_.CommitFetch(key_, sequence_, std::move(snapshot), &evictions);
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

void LogCacheMetrics(const ProxyCacheMetrics& metrics) {
  BOOST_LOG_TRIVIAL(info) << "[CacheMetrics] outcome=" << metrics.outcome
                          << " status=" << metrics.status
                          << " upstream_ms=" << metrics.upstream_ms
                          << " eviction_count=" << metrics.evictions
                          << " upstream_attempted=" << (metrics.fetched ? 1 : 0);
}

class CacheMetrics {
 public:
  explicit CacheMetrics(const ProxyMetricsSink& sink) : sink_(sink) {}

  ~CacheMetrics() noexcept {
    try {
      sink_(values);
    } catch (...) {
      // Dropping a metric must not interfere with a response or unwinding.
    }
  }

  Response Finish(Response response, const char* outcome) {
    values.status = response.result_int();
    values.outcome = outcome;
    return response;
  }

  ProxyCacheMetrics values;

 private:
  const ProxyMetricsSink& sink_;
};

class Backend {
 public:
  Backend(const CachingProxyConfig& config, ProxyOriginFetch fetch,
          std::function<CacheFreshness::Clock::time_point()> now,
          std::function<CacheFreshness::WallClock::time_point()> wall_now,
          ProxyMetricsSink metrics_sink)
      : enabled_(config.cache_max_bytes != 0),
        limit_(config.max_inflight),
        cache_(config.cache_max_bytes, config.cache_max_entries,
               config.cache_max_object_bytes),
        fetch_(std::move(fetch)),
        now_(std::move(now)),
        wall_now_(std::move(wall_now)),
        metrics_sink_(std::move(metrics_sink)) {}

  Response Serve(const Request& request) {
    CacheMetrics metrics(metrics_sink_);
    const auto decision = CachePolicy::EvaluateRequest(request);
    if (decision.reject_request) {
      return metrics.Finish(
          EmptyResponse(http::status::forbidden, request.version()),
          "REJECTED");
    }

    const std::string key(request.target());
    const auto lookup_time = now_();
    if (enabled_ && decision.allow_lookup) {
      if (auto snapshot = cache_.Get(key, lookup_time)) {
        auto response = CacheFreshness::BuildCachedResponse(*snapshot, lookup_time);
        response.version(request.version());
        return metrics.Finish(std::move(response), "HIT");
      }
    }
    if (!decision.allow_upstream) {
      return metrics.Finish(
          EmptyResponse(http::status::gateway_timeout, request.version()),
          "UNCACHED");
    }

    OriginPermit permit(active_, limit_);
    if (!permit) {
      return metrics.Finish(
          EmptyResponse(http::status::service_unavailable, request.version()),
          "OVERLOADED");
    }

    const bool can_store = enabled_ && decision.allow_store;
    FetchRegistration registration(cache_, key, can_store);
    const auto request_time = now_();
    metrics.values.fetched = true;
    auto result = fetch_(request);
    const auto response_time = now_();
    metrics.values.upstream_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        response_time - request_time).count();
    if (result.error) {
      return metrics.Finish(EmptyResponse(*result.error, request.version()),
                            "ERROR");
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
                                             freshness.initial_age},
                            metrics.values.evictions);
      } else {
        registration.Invalidate();
      }
    }
    if (response.result_int() >= 500) {
      return metrics.Finish(std::move(response), "ERROR");
    }
    return metrics.Finish(std::move(response),
                          enabled_ && decision.allow_lookup ? "MISS" : "BYPASS");
  }

 private:
  const bool enabled_;
  const std::size_t limit_;
  CacheStore cache_;
  const ProxyOriginFetch fetch_;
  const std::function<CacheFreshness::Clock::time_point()> now_;
  const std::function<CacheFreshness::WallClock::time_point()> wall_now_;
  const ProxyMetricsSink metrics_sink_;
  std::atomic<std::size_t> active_{0};
};

}  // namespace

CachingProxyHandler::Forward MakeCachingProxyBackend(
    const CachingProxyConfig& config, ProxyOriginFetch fetch,
    std::function<CacheFreshness::Clock::time_point()> now,
    std::function<CacheFreshness::WallClock::time_point()> wall_now,
    ProxyMetricsSink metrics_sink) {
  if (!metrics_sink) metrics_sink = LogCacheMetrics;
  auto backend = std::make_shared<Backend>(config, std::move(fetch),
                                          std::move(now), std::move(wall_now),
                                          std::move(metrics_sink));
  return [backend](const Request& request) { return backend->Serve(request); };
}
