#ifndef CACHING_PROXY_BACKEND_H
#define CACHING_PROXY_BACKEND_H

#include <boost/optional.hpp>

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

CachingProxyHandler::Forward MakeCachingProxyBackend(
    const CachingProxyConfig& config, ProxyOriginFetch fetch,
    std::function<CacheFreshness::Clock::time_point()> now =
        CacheFreshness::Clock::now,
    std::function<CacheFreshness::WallClock::time_point()> wall_now =
        CacheFreshness::WallClock::now);

ProxyOriginFetch MakeProxyOriginFetch(const CachingProxyConfig& config);

#endif  // CACHING_PROXY_BACKEND_H
