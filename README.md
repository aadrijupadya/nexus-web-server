# git-good web server

A C++ HTTP server built on Boost (Asio, Beast, Log). It reads an Nginx-style config file, routes each request to a handler by URL prefix, and ships with four handlers: `echo`, `static`, `crud`, and `not_found`.

## Dependencies

- A C++14 compiler and CMake 3.10 or newer
- Boost 1.66+ (1.83.0 used in base image) with `system`, `log`, and `log_setup` (Boost.Log also needs `libboost-regex-dev`), linked statically
- GoogleTest sources at `/usr/src/googletest`
- `gcovr` (required for the documented coverage build)

The CS130 dev container (`docker/base.Dockerfile`) provides all of these. Outside it, CMake fails on the Boost or GoogleTest lookup.

## Source layout

- `include/`: headers. `http_types.h` (Request/Response), `request_handler.h` (handler interface), one header per handler, `handler_factory.h`, `request_router.h`, `config_parser.h`, `server.h`, `session.h`
- `src/`: implementations and `server_main.cc` (entry point)
- `tests/`: GoogleTest unit tests (`*_test.cc`) and integration scripts (`*_integration_test.sh`). See also `tests/README.md`
- `my_config`: local config (port 8080, roots `./www` and `./www2`, CRUD data in `./crud_data`)
- `docker_config`: config used in the Docker image (port 80, CRUD data in `/mnt/storage/crud`)
- `www/`, `www2/`: sample static content
- `docker/`: `base.Dockerfile`, `Dockerfile`, `coverage.Dockerfile`, `cloudbuild.yaml`
- `cmake/`: coverage report configuration
- `release_latest.sh`: promotes the `:latest` image to `:release`

Request flow: `Server` accepts a connection, `Session` parses the HTTP request into a `Request`, `RequestRouter` picks a handler, the handler runs on a dedicated request thread and returns a `Response`, and `Session` serializes and writes it.

## Build, test, run

Run these in the dev container. In-source builds are rejected.

```bash
mkdir -p build && cd build
cmake ..
make -j
ctest --output-on-failure
cd ..
./build/bin/webserver my_config
```

The server listens on http://localhost:8080. Run it from the directory that contains the config and the static roots (the repository root): relative `root` paths in the config resolve against the server's working directory, not the config file's location. From another directory, use absolute roots.

Try it:

```bash
curl -i localhost:8080/echo
curl -i localhost:8080/static/index.html
curl -i localhost:8080/nope
```

The first two return 200 and the last returns 404 from the `not_found` handler.

Coverage: `(cd build && cmake -DCMAKE_BUILD_TYPE=Coverage .. && make coverage)` (see `cmake/CodeCoverageReportConfig.cmake`). The generated report is output to `build/report/index.html`.  

### Docker

`docker/Dockerfile` builds in the `git-good:base` image and runs cmake, make, and ctest, so a failing test fails the image build. It then copies the `webserver` binary, `docker_config`, `www/`, and `www2/` into a slim image that runs `./webserver docker_config` on port 80. Any static directory referenced in `docker_config` must also be `COPY`ed in `docker/Dockerfile`. Cloud Build (`docker/cloudbuild.yaml`) builds, tests, and reports coverage after each merge to `main`.

### Compute Engine CRUD storage

Attach a zonal 10 GB Balanced Persistent Disk named `webserver-storage` to
`git-good-vm` in `us-west1-b`, with no snapshot schedule and automatic
deletion disabled. On this Ubuntu VM, mount the ext4 disk by UUID at
`/mnt/storage` via `/etc/fstab`. Give the `web-server` Docker container a
read/write bind mount from `/mnt/storage` on the host to `/mnt/storage` in
the container. The `/api` handler writes to `/mnt/storage/crud`. Preserve
the container's `127.0.0.1:8080:80` port binding for Nginx and its
`unless-stopped` restart policy.

In a shell with access to the deployed server, set `BASE_URL` to the server's
HTTP URL. Run the following in the same shell so the record ID survives both
restarts.

```bash
entity="Assignment8Persistence-$(date +%s)"
payload='{"assignment":8,"check":"persistent-disk"}'
created=$(curl -fsS -H 'Content-Type: application/json' \
    --data-binary "$payload" "$BASE_URL/api/$entity")
id=$(printf '%s' "$created" | python3 -c 'import json,sys; print(json.load(sys.stdin)["id"])')
record="$BASE_URL/api/$entity/$id"
```

Compare the response to the original payload before restarting anything, after
restarting the webserver container, and again after restarting the VM. Wait for
the HTTP service to come back before each check.

```bash
actual=$(curl -fsS "$record") && test "$actual" = "$payload"
```

On the VM, confirm with `docker inspect` that the webserver container has a
read/write mount at `/mnt/storage`. After both checks pass, remove the test
record with `curl -fsS -X DELETE "$record"`.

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
- Every `location` needs a `handler` type: `echo`, `static`, `crud`, or `not_found`.
- `static` requires a `root` directive (relative or absolute).
- `crud` requires a `data_path` directive, the directory records are stored under. It is created on the first write.
- The same handler type can appear on several locations with different options, e.g. `/static` and `/static2` with different roots.
- A `/` location is required. The server refuses to start without one; `location / { handler not_found; }` is the usual choice.
- Invalid config is rejected at startup, before the server listens.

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

Tests: `crud_handler_test` (handler with `FakeCrudStore`), `file_crud_store_test`, `fake_crud_store_test`, and `crud_integration_test` (real server with a temporary `data_path`) run as part of `ctest`. To run only these, use `ctest --test-dir build -R '[Cc]rud' --output-on-failure`. See `tests/README.md` for details.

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

- Handlers are created once at startup and serve every request for their location, so keep per-request state local to `handle_request()` and synchronize access to mutable shared state.
- Configuration comes through the constructor. There is no `Init()`. The factory reads config values; handlers never see the parsed config.
- Report errors as a `Response` with the right status, not an exception.
- Set `Content-Type`, fill `body()`, and call `prepare_payload()` so `Content-Length` is correct. `Session` serializes the response.

Constructors: `EchoHandler()` and `NotFoundHandler()` take no arguments. `StaticFileHandler(root_directory, url_prefix)` takes the root first, then the URL prefix; a one-argument form takes only the root.

## Worked example: adding a `health` handler

This adds a handler that replies 200 OK with the body "ok". `not_found_handler.*` is the smallest real reference. For a handler with options, see how the `static` branch in `src/handler_factory.cc` reads `root`.

1. `include/health_handler.h`

```cpp
#ifndef HEALTH_HANDLER_H
#define HEALTH_HANDLER_H

#include "request_handler.h"

// Answers every request with 200 OK and the body "ok".
class HealthHandler : public RequestHandler {
 public:
  Response handle_request(const Request& request) override;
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
  response.body() = "ok";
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

Also add `health_handler_test` to the `TESTS` list in `generate_coverage_report(...)`, and add a `CreatesHealthHandler in `tests/handler_factory_test.cc`. Add an invalid-option factory test alongside it.

6. Config: add to `my_config` and `docker_config`:

```
location /health {
    handler health;
}
```

7. Integration test: add a `/health` location block to the temporary configuration generated inside `tests/routing_integration_test.sh`, and add a request assertion.

Every change should build and pass `ctest`. Cloud Build runs the full suite and coverage after each merge, and a broken build counts against the team.

## Deploying the caching proxy

On the Compute Engine VM, the web image reads `docker_config` and forwards
`/proxy` to the `proxy-origin` service over the Compose network. Only the
web server is exposed to Nginx on `127.0.0.1:8080`. The origin is a demo
fixture serving public responses with a 60-second freshness lifetime. The
proxy supports GET, keeps query strings in the cache key, rejects Cookie or
Authorization requests with 403, and bypasses the cache for requests such as
Range. To turn caching off for this route, set `cache_max_bytes 0;`.

Cloud Build produces the web and origin images. After a successful build,
save both image digests from that build in `docker/proxy-release.env` on
the VM. Replace the digest placeholders with real values.

```dotenv
WEB_IMAGE=gcr.io/git-good-511122/git-good@sha256:WEB_DIGEST
ORIGIN_IMAGE=gcr.io/git-good-511122/git-good-origin@sha256:ORIGIN_DIGEST
```

From the repository root, pull both images before stopping the original
container. On the first migration, disable its restart policy before
stopping it so it cannot retake port 8080 after a reboot. Keep the old
container for rollback and preserve the existing `/mnt/storage` mount.

```bash
docker compose --env-file docker/proxy-release.env -f docker/proxy-compose.yaml pull
docker update --restart=no web-server
docker stop web-server
docker compose --env-file docker/proxy-release.env -f docker/proxy-compose.yaml up -d
bash tests/proxy_deploy_smoke.sh http://127.0.0.1:8080
```

Compose waits for the origin health check before starting the web service.
The smoke check verifies that a cold response has no `Age` header and that
a hit includes one and reuses the origin request number. It also checks
static, echo, CRUD, and health under proxy load.

For a first-migration rollback, use the same env file for `down`, since
Compose resolves both image values even when removing containers. Restore
the original container and restart policy.

```bash
docker compose --env-file docker/proxy-release.env -f docker/proxy-compose.yaml down
docker start web-server
docker update --restart=unless-stopped web-server
```

For subsequent rollbacks, put both previous tested digests in
`docker/proxy-release.env` and rerun Compose with that file. Both rollback
procedures preserve the CRUD bind mount.

For local development, run `python3 docker/proxy_origin.py` in one terminal
and `./build/bin/webserver my_config` in another. Send requests to
`http://127.0.0.1:8080/proxy/demo`.

### Cloud Monitoring

Use the VM's existing Cloud Logging collector for the web container's stdout.
Confirm that the collector includes the Compose web service, since its container
name differs from the original standalone container. The metric definitions
expect each stdout line in `textPayload`.

Create the metrics before sending test traffic to the deployment. Run these
commands from the repository root with `PROJECT_ID` set to the team's project.

```bash
for metric in requests upstream evictions; do
  gcloud logging metrics create "git_good_proxy_${metric}" \
    --project "$PROJECT_ID" \
    --config-from-file "docker/monitoring/proxy-${metric}.yaml"
done
gcloud monitoring dashboards create --project "$PROJECT_ID" \
  --config-from-file docker/monitoring/proxy-dashboard.json
```

Use `gcloud logging metrics update` to apply changes to existing
definitions. In Logs Explorer, search for
`resource.type="gce_instance" AND textPayload:"[CacheMetrics]"` after the
smoke test. The cache hit ratio uses
`HIT / (HIT + MISS)`. The numerator's `or 0 * ...` uses the miss series
to display zero when there are misses and Cloud Monitoring has no hit
series for that window. The latency chart only samples attempted origin
requests, and the eviction chart sums capacity evictions over five minutes.
Generate more than 128 distinct fresh cache keys to exercise evictions with
the deploy configuration.
