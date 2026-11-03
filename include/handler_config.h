
#ifndef HANDLER_CONFIG_H
#define HANDLER_CONFIG_H

#include "config_parser.h"
#include "request_router.h"

#include <memory>

std::shared_ptr<RequestRouter> BuildRouter(const NginxConfig& config);

// Returns the value of the first "port N;" statement (at any nesting level),
// or -1 if it is absent or not a plain integer in 1-65535.
int GetPort(const NginxConfig& config);

// Distinguishes a missing port from a malformed one.
enum class PortStatus { kOk, kMissing, kInvalid };

// Finds the first "port" directive (at any nesting level), in order.
// kOk: *port is set. kInvalid: the directive is malformed (wrong arity,
// non-numeric, or outside 1-65535) and the search stops there, so a later
// valid port cannot mask it. kMissing: no port directive exists.
PortStatus FindPort(const NginxConfig& config, int* port);

#endif
