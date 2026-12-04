#ifndef CACHING_PROXY_HANDLER_H
#define CACHING_PROXY_HANDLER_H

#include <functional>
#include <string>

#include "request_handler.h"

class CachingProxyHandler : public RequestHandler {
 public:
  using Forward = std::function<Response(const Request&)>;

  CachingProxyHandler(std::string prefix, Forward forward);

  bool MatchesPath(const std::string& path,
                   const std::string& prefix) const override;
  Response handle_request(const Request& request) override;
  bool RedactQueryInLogs(const Request&) const override { return true; }
  std::string HandlerName(const Request&) const override {
    return "CachingProxyHandler";
  }

 private:
  const std::string prefix_;
  const Forward forward_;
};

#endif  // CACHING_PROXY_HANDLER_H
