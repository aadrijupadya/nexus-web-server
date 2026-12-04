#ifndef PROXY_HTTP_HEADERS_H
#define PROXY_HTTP_HEADERS_H

#include "http_types.h"

void RemoveHopByHopHeaders(http::fields& headers);

#endif  // PROXY_HTTP_HEADERS_H
