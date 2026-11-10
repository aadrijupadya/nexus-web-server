
#ifndef HANDLER_CONFIG_H
#define HANDLER_CONFIG_H

#include "config_parser.h"
#include "request_router.h"

#include <memory>

std::shared_ptr<RequestRouter> BuildRouter(const NginxConfig& config);

// Returns the value of the first top-level "port N;" statement, or -1
// if it is absent or not a plain integer in 1-65535.
int GetPort(const NginxConfig& config);

// Distinguishes a missing port from a malformed one.
enum class PortStatus { kOk, kMissing, kInvalid };

// Finds the top-level "port" directive. Only a top-level port counts:
// a port inside any nested block (a location, a server block, or
// anything else) is invalid, as are duplicate or malformed top-level
// ports. kOk: *port is set. kInvalid: the directive is malformed
// (wrong arity, non-numeric, or outside 1-65535), nested, or
// duplicated, and the search stops there, so a later valid port cannot
// mask it. kMissing: no port directive exists.
PortStatus FindPort(const NginxConfig& config, int* port);

// True if the config has a top-level "location /" block. Startup
// requires a configured "/" location; see server_main.cc.
bool HasRootLocation(const NginxConfig& config);

#endif
