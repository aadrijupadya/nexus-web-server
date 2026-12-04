#ifndef CACHING_PROXY_CONFIG_H
#define CACHING_PROXY_CONFIG_H

#include <chrono>
#include <cstddef>
#include <string>

#include "config_parser.h"

struct CachingProxyConfig {
  std::string upstream_host;
  unsigned upstream_port;
  std::chrono::milliseconds upstream_timeout;
  std::size_t max_response_bytes;
  std::size_t max_inflight;
  std::size_t cache_max_bytes;
  std::size_t cache_max_entries;
  std::size_t cache_max_object_bytes;
};

CachingProxyConfig ParseCachingProxyConfig(const NginxConfig& config,
                                           const std::string& location);

#endif  // CACHING_PROXY_CONFIG_H
