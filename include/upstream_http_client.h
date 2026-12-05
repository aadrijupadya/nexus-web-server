#ifndef UPSTREAM_HTTP_CLIENT_H
#define UPSTREAM_HTTP_CLIENT_H

#include <chrono>
#include <cstddef>
#include <mutex>
#include <string>

#include "caching_proxy_config.h"
#include "http_types.h"

// Synchronous HTTP client that fetches a response from the configured
// upstream origin. It is the "forward" function for CachingProxyHandler:
// the handler strips the route prefix, then this client performs the
// fetch against the origin host and returns whatever the origin sent.
//
// The client is safe to call from several worker threads at once
// (RequestHandler::handle_request runs on the server's worker pool).
// At most max_inflight fetches run concurrently; extra callers fail
// fast with 503 Service Unavailable instead of waiting (the backend's
// OriginPermit does the same). Each fetch is bounded by one deadline
// covering the whole fetch, and any failure becomes a local error
// response instead of an exception: 504 Gateway Timeout when the
// deadline fires, 502 Bad Gateway for other failures, so a dead or
// slow origin degrades to an error page rather than hanging the worker.
class UpstreamHttpClient {
 public:
  UpstreamHttpClient(std::string host, unsigned short port,
                     std::chrono::milliseconds timeout,
                     std::size_t max_response_bytes, std::size_t max_inflight);

  // Build directly from a parsed caching_proxy location block, so the
  // handler factory can wire the client without re-reading options.
  explicit UpstreamHttpClient(const CachingProxyConfig& config);

  // Fetch the request from the origin. The request target is sent as
  // given; callers (CachingProxyHandler) rewrite it to the origin path
  // first. Only an allowlist of safe headers is forwarded (no Cookie,
  // Authorization, or hop-by-hop headers); the Host header is set to
  // the upstream host.
  Response Fetch(const Request& request) const;

 private:
  std::string host_;
  unsigned short port_;
  std::chrono::milliseconds timeout_;
  std::size_t max_response_bytes_;
  std::size_t max_inflight_;

  // Guards inflight_. Mutable so Fetch can stay const (it matches the
  // CachingProxyHandler::Forward signature).
  mutable std::mutex mutex_;
  mutable std::size_t inflight_ = 0;
};

#endif  // UPSTREAM_HTTP_CLIENT_H
