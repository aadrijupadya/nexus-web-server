# Technical architecture

## Overview

One process, one listening port. The config file is parsed once at startup into a routing table of long-lived handlers. Each connection carries one request.

![Startup builds the router once; each request goes from the event loop to a request thread, through the router, to one of six handlers](diagrams/overview.svg)

## Components

| Component | Source | Responsibility |
| --- | --- | --- |
| Entry point | `src/server_main.cc` | Logging, config validation, signal handling, event loop |
| Config parser | `src/config_parser.cc` | Tokenizes Nginx-style syntax into a statement tree |
| Router builder | `src/handler_config.cc` | Validates `port` and `location` blocks |
| Handler factory | `src/handler_factory.cc` | The only place concrete handlers are constructed |
| Server | `src/server.cc` | Accepts connections and dispatches request threads |
| Session | `src/session.cc` | Per-connection HTTP read, handler call, write, metrics |
| Router | `src/request_router.cc` | Longest-prefix match; is itself a `RequestHandler` |

Every handler implements `RequestHandler` (`include/request_handler.h`): a `Request` goes in and a `Response` comes out. Handlers never touch sockets or the parsed config.

## Startup

1. Initialize logging to the console and a rotating file.
2. Parse the config file.
3. Require a valid top-level `port` and a `location /`.
4. Build the router. Each handler validates its own options.
5. Listen, then run the Asio event loop until SIGINT or SIGTERM.

Any invalid config stops startup before the server listens.

## Request lifecycle

![Request lifecycle across the client, event loop, request thread, and router/handler](diagrams/request-lifecycle.svg)

1. `server` accepts a socket and creates a `session`.
2. `session` reads asynchronously until Beast has a complete request. Headers are capped at 8 KiB and bodies at 1 MiB. Malformed HTTP gets a 400 without reaching a handler.
3. The request is dispatched to its own thread with `std::async`.
4. The router picks a handler, which returns a `Response`. An exception becomes a 500.
5. The write is posted back to the event loop, and the socket closes afterwards.

## Concurrency

- One thread runs the event loop: accepts, reads and writes.
- Each request's handler runs on its own thread, so a slow handler does not block the loop.
- Handlers are shared across those threads and must synchronize mutable state. `FileCrudStore` and `CacheStore` each use a mutex.

## Storage (CRUD)

`CrudHandler` handles HTTP semantics and validation. It depends on the `CrudStore` interface, with two implementations: `FileCrudStore` (one file per record at `<data_path>/<entity>/<id>`) and `FakeCrudStore` (in memory, for tests).

## Caching proxy

| Layer | Source | Responsibility |
| --- | --- | --- |
| Handler | `caching_proxy_handler.cc` | Allows GET only, strips the route prefix |
| Backend | `caching_proxy_backend.cc` | Cache lookup, concurrency limit, fetch, store, metrics |
| Request and response policy | `cache_policy.cc` | Decides what may be read from or written to the cache |
| Freshness | `cache_freshness.cc` | Computes age and expiry from `Age`, `Date` and the TTL |
| Store | `cache_store.cc` | Thread-safe LRU bounded by bytes, entries and object size |
| Origin fetch | `proxy_origin_fetch.cc` | DNS, connect and HTTP exchange under one deadline |

![Caching proxy decision path from credential check to cache hit, overload, origin fetch, and store](diagrams/caching-proxy.svg)

For each request:

1. Requests with `Cookie` or `Authorization` are rejected with 403.
2. A fresh cached entry is returned with an `Age` header.
3. Otherwise a fetch starts if fewer than `max_inflight` are running; if not, the response is 503.
4. The response is stored only if it is a 200 with a positive `max-age` or `s-maxage`, and has no `Set-Cookie`, `Vary`, `Content-Range` or restrictive `Cache-Control`.

The cache key is the request target after prefix removal, query string included. Each fetch takes a sequence number, so a slow older fetch cannot overwrite the result of a newer one.

`src/upstream_http_client.cc` is a second origin client. It is built and tested, but the handler factory does not use it.

## Observability

| Log line | Emitted by | Fields |
| --- | --- | --- |
| `[ResponseMetrics]` | session | `code`, `path`, `ip`, `handler`, `latency_ms` |
| `[CacheMetrics]` | proxy backend | `outcome`, `status`, `upstream_ms`, `eviction_count`, `upstream_attempted` |

Proxy routes drop the query string from request logs. Cloud Monitoring builds log-based metrics from these lines using the definitions in `docker/monitoring/`.

## Build and deployment

CMake splits the code into libraries (config parser, stores, caching, handlers, server) that the binary and the tests share. In production the server runs in a Docker container on Compute Engine, bound to localhost behind Nginx, with CRUD data on a persistent disk. See [deployment](deployment.md).
