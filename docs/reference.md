# Reference

Configuration, routing, the CRUD API, and how to write a handler.

## Configuration

Nginx-style syntax: statements end in `;`, blocks use `{ }`. The port is a top-level directive (no `server` block). Each handler is a `location` block.

```
port 8080;

location /echo {
    handler echo;
}

location /static {
    handler static;
    root ./www;
}

location /api {
    handler crud;
    data_path ./crud_data;
}

location / {
    handler not_found;
}
```

- `port` must be a valid nonzero port.
- Every `location` needs a `handler` type: `echo`, `static`, `crud`, `health`, `caching_proxy`, or `not_found`.
- `static` requires a `root` directive (relative or absolute).
- `crud` requires a `data_path` directive, the directory records are stored under. It is created on the first write.
- The same handler type can appear on several locations with different options, e.g. `/static` and `/static2` with different roots.
- `health` takes no options and answers 200 `OK`.
- `caching_proxy` requires all the options listed under [Caching proxy options](#caching-proxy-options).
- A `/` location is required. The server refuses to start without one; `location / { handler not_found; }` is the usual choice.
- Invalid config is rejected at startup, before the server listens.

### Caching proxy options

```
location /proxy {
    handler caching_proxy;
    upstream_host 127.0.0.1;
    upstream_port 8081;
    upstream_timeout_ms 2000;
    max_response_bytes 1048576;
    max_inflight 25;
    cache_max_bytes 8388608;
    cache_max_entries 128;
    cache_max_object_bytes 1048576;
}
```

| Option | Meaning |
| --- | --- |
| `upstream_host`, `upstream_port` | Origin to forward to (plain HTTP) |
| `upstream_timeout_ms` | Deadline covering DNS, connect, write and read |
| `max_response_bytes` | Largest origin response body accepted |
| `max_inflight` | Concurrent origin fetches before returning 503 |
| `cache_max_bytes` | Total cache budget; `0` turns caching off |
| `cache_max_entries` | Maximum cached responses |
| `cache_max_object_bytes` | Largest cacheable response; must not exceed `max_response_bytes`, or `cache_max_bytes` when caching is on |

## Routing

The router picks the handler whose location is the longest literal prefix of the request path. The query string and fragment are ignored for matching.

- `/static/images/cat.jpg` goes to `/static` unless a longer location matches.
- Matching is literal, not per path segment: `/echo2` matches `/echo`.
- `StaticFileHandler` only serves paths equal to its prefix or continuing with `/`, so `/static2/x` reaching a `/static` handler returns 404.
- Matching is case sensitive. Duplicate configured prefixes cause a startup error (note that `/static` and `/static/` are treated as the same configured location).

## CRUD API

A `crud` location, e.g. `location /api { handler crud; data_path ./crud_data; }`, stores JSON documents at `<data_path>/<entity>/<id>`. Each entity has its own ID space, and every response is `application/json`.

| Request | Success | Errors |
| --- | --- | --- |
| `POST /api/<entity>` | 201 `{"id": N}`, N is the lowest free ID | 400 if the body is not valid JSON |
| `GET /api/<entity>` | 200 `[1, 2]`, `[]` if there are none | |
| `GET /api/<entity>/<id>` | 200 stored JSON | 404 if missing |
| `PUT /api/<entity>/<id>` | 201 if created, 200 if replaced, `{"id": N}` | 400 if the body is not valid JSON |
| `DELETE /api/<entity>/<id>` | 204 | 404 if missing |

- Errors have a body like `{"error": "not found"}`.
- An ID must be a positive integer, and a path must be exactly `/<entity>` or `/<entity>/<id>` (no trailing slash); otherwise 400.
- Path segments are percent-decoded once, so `/api/Running%20Shoes` is the entity `Running Shoes`. A malformed escape such as `%zz` returns 400.
- Any other method gets 405 with an `Allow` header, e.g. `PUT /api/<entity>` or `POST /api/<entity>/<id>`.
- A storage failure returns 500.

Other edge cases:

- Any valid JSON value is accepted (object, array, string, number, ...). It is stored byte for byte and returned unchanged by GET. An empty body is not valid JSON, so it gets 400. The `Content-Type` request header is not checked.
- POST fills the lowest free ID, so IDs freed by DELETE are reused and IDs already set with PUT are skipped.
- IDs go up to 18446744073709551615 (64-bit). Leading zeros are allowed, so `/api/Shoes/007` is ID 7.
- Entity names are case sensitive: `Shoes` and `shoes` are separate. `.`, `..`, or a name that contains `/` or `\` after decoding (e.g. `/api/a%2Fb`) returns 400 `{"error": "invalid entity name"}`, so requests cannot reach files outside `data_path`.
- An entity that was never written has no IDs: listing it returns `[]`, and GET or DELETE of any ID returns 404.
- The query string and fragment are ignored. As with `static`, a path that only shares the prefix literally, such as `/api2/Shoes` reaching `/api`, returns 404.
- Records are plain files, so they survive a server restart. A relative `data_path` resolves against the server's working directory, like `root`. In Docker, `/mnt/storage/crud` is inside the container, so records are lost when the container is replaced unless the Persistent Disk is mounted read/write at `/mnt/storage`.

Try it with the server running on `my_config`:

```bash
curl -i -X POST localhost:8080/api/Shoes -d '{"name": "runner", "size": 10}'  # 201 {"id": 1}
curl -i localhost:8080/api/Shoes/1                                            # 200 {"name": "runner", "size": 10}
curl -i -X PUT localhost:8080/api/Shoes/1 -d '{"name": "runner", "size": 11}' # 200 {"id": 1}
curl -i localhost:8080/api/Shoes                                              # 200 [1]
curl -i -X DELETE localhost:8080/api/Shoes/1                                  # 204
curl -i localhost:8080/api/Shoes/1                                            # 404 {"error": "not found"}
```

Tests: `crud_handler_test` (handler with `FakeCrudStore`), `file_crud_store_test`, `fake_crud_store_test`, and `crud_integration_test` (real server with a temporary `data_path`) run as part of `ctest`. To run only these, use `ctest --test-dir build -R '[Cc]rud' --output-on-failure`. See [tests/README.md](../tests/README.md) for details.

## Handler API

`include/http_types.h` defines the types (Boost.Beast):

```cpp
using Request  = http::request<http::string_body>;
using Response = http::response<http::string_body>;
```

Every handler implements `include/request_handler.h`:

```cpp
class RequestHandler {
 public:
  virtual ~RequestHandler() = default;
  virtual Response handle_request(const Request& request) = 0;
};
```

The interface also has optional overrides: `HandlerName()` (reported in logs), `MatchesPath()` (custom route matching) and `RedactQueryInLogs()`.

- Handlers are created once at startup and serve every request for their location, so keep per-request state local to `handle_request()` and synchronize access to mutable shared state.
- Configuration comes through the constructor. There is no `Init()`. The factory reads config values; handlers never see the parsed config.
- Report errors as a `Response` with the right status, not an exception.
- Set `Content-Type`, fill `body()`, and call `prepare_payload()` so `Content-Length` is correct. `Session` serializes the response.

Constructors: `EchoHandler()` and `NotFoundHandler()` take no arguments. `StaticFileHandler(root_directory, url_prefix)` takes the root first, then the URL prefix; a one-argument form takes only the root.

## Worked example: adding a `health` handler

This walks through how the built-in `health` handler, which replies 200 OK with the body "OK", was added. Follow the same steps for a new type. `not_found_handler.*` is the smallest real reference. For a handler with options, see how the `static` branch in `src/handler_factory.cc` reads `root`.

1. `include/health_handler.h`

```cpp
#ifndef HEALTH_HANDLER_H
#define HEALTH_HANDLER_H

#include "request_handler.h"

// Answers every request with 200 OK and the body "OK".
class HealthHandler : public RequestHandler {
 public:
  Response handle_request(const Request& request) override;

  std::string HandlerName(const Request&) const override {
    return "HealthHandler";
  }
};

#endif
```

2. `src/health_handler.cc`

```cpp
#include "health_handler.h"

Response HealthHandler::handle_request(const Request& request) {
  Response response{http::status::ok, request.version()};
  response.set(http::field::content_type, "text/plain");
  response.keep_alive(false);
  response.body() = "OK";
  response.prepare_payload();
  return response;
}
```

3. Build: add `src/health_handler.cc` to the `request_handlers` library in `CMakeLists.txt`.

4. Factory: in `src/handler_factory.cc`, include `health_handler.h` and add a branch next to the `not_found` one, matching its option checks:

```cpp
if (handler_type == "health") {
  RequireNoOptions(handler_type, location, location_config);
  return std::make_shared<HealthHandler>();
}
```

The router and server do not change. Run `grep -rn "not_found" src include` to find any other place that lists valid handler types.

5. Tests: create `tests/health_handler_test.cc` (copy `tests/not_found_handler_test.cc`), then add to `CMakeLists.txt`:

```cmake
add_executable(health_handler_test tests/health_handler_test.cc)
target_link_libraries(health_handler_test PRIVATE request_handlers gtest_main)
gtest_discover_tests(health_handler_test)
```

Also add `health_handler_test` to the `TESTS` list in `generate_coverage_report(...)`, and add a `CreatesHealthHandler` test in `tests/handler_factory_test.cc`. Add an invalid-option factory test alongside it.

6. Config: add to `my_config` and `docker_config`:

```
location /health {
    handler health;
}
```

7. Integration test: add a `/health` location block to the temporary configuration generated inside `tests/routing_integration_test.sh`, and add a request assertion.

Every change should build and pass `ctest`. Cloud Build runs the full suite and coverage after each merge.
