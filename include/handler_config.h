
#ifndef HANDLER_CONFIG_H
#define HANDLER_CONFIG_H

#include "config_parser.h"
#include "request_router.h"

#include <memory>

std::shared_ptr<RequestRouter> BuildRouter(const NginxConfig& config);

#endif
