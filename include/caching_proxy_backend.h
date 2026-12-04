#ifndef CACHING_PROXY_BACKEND_H
#define CACHING_PROXY_BACKEND_H

#include <boost/optional.hpp>

#include <cstddef>
#include <functional>

#include "cache_freshness.h"
#include "caching_proxy_config.h"
#include "caching_proxy_handler.h"

struct ProxyFetchResult {
  Response response;
  boost::optional<http::status> error = boost::none;
};

// A fetch returns a parsed origin response, or a local HTTP error status.
using ProxyOriginFetch = std::function<ProxyFetchResult(const Request&)>;

struct ProxyCacheMetrics {
  const char* outcome = "ERROR";
  unsigned status = 500;
  bool fetched = false;
  long long upstream_ms = 0;
  std::size_t evictions = 0;
};

// The sink can be called concurrently by request workers.
using ProxyMetricsSink = std::function<void(const ProxyCacheMetrics&)>;

CachingProxyHandler::Forward MakeCachingProxyBackend(
    const CachingProxyConfig& config, ProxyOriginFetch fetch,
    std::function<CacheFreshness::Clock::time_point()> now =
        CacheFreshness::Clock::now,
    std::function<CacheFreshness::WallClock::time_point()> wall_now =
        CacheFreshness::WallClock::now,
    ProxyMetricsSink metrics_sink = {});

ProxyOriginFetch MakeProxyOriginFetch(const CachingProxyConfig& config);

#endif  // CACHING_PROXY_BACKEND_H
