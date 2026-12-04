#ifndef HANDLER_FACTORY_H
#define HANDLER_FACTORY_H

#include "config_parser.h"
#include "request_handler.h"

#include <memory>
#include <string>

// Creates a long-lived request handler from a validated location block.
//
// handler_type is one of the common-API names: "echo", "static", "crud",
// "health", "caching_proxy", or "not_found". location is the URL prefix the handler is routed under
// (used as the static handler's URL prefix). location_config is the
// parsed location block; the factory reads handler-specific options out
// of it, such as the named "root" directive for static handlers or
// "data_path" for crud handlers.
//
// The factory owns all concrete handler construction: nothing else in
// the server should include a concrete handler header to build one.
// The parsed config is never passed into a handler itself.
//
// Throws std::runtime_error for an unknown handler type or invalid
// arguments, with the handler type and location in the message.
std::shared_ptr<RequestHandler> CreateHandler(
    const std::string& handler_type,
    const std::string& location,
    const NginxConfig& location_config);

#endif
