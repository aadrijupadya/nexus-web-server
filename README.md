# git-good web server

An HTTP/1.1 server written in C++. It reads an Nginx-style config file and routes each request by URL prefix to one of six handlers:

| Handler | Purpose |
| --- | --- |
| `echo` | Returns the request it received |
| `static` | Serves files from a directory |
| `crud` | Stores JSON documents on disk behind a REST API |
| `caching_proxy` | Forwards GET requests to an origin and caches the responses in memory |
| `health` | Liveness check |
| `not_found` | Default 404 |

## Technologies

- C++14, CMake
- Boost: Asio (networking), Beast (HTTP), JSON, Filesystem, Log
- GoogleTest and shell integration tests, `gcovr` for coverage
- Docker, Google Cloud Build, Compute Engine, Cloud Monitoring

## Dependencies

- A C++14 compiler and CMake 3.10+
- Boost 1.75+ (the base image has 1.83) with `system`, `filesystem`, `log` and `log_setup`, plus `libboost-regex-dev`, linked statically
- GoogleTest sources at `/usr/src/googletest`
- `gcovr` for the coverage build
- Python 3 to run the demo proxy origin

`docker/base.Dockerfile` installs the build dependencies on Ubuntu Noble.

## Run

### With Docker

From the repository root:

```bash
docker build -t git-good:base -f docker/base.Dockerfile .
docker build -t git-good -f docker/Dockerfile .   # also runs the tests
docker run --rm -p 8080:80 git-good
```

`/proxy` needs the origin service, so it only works under [Compose](docs/deployment.md#deploying-the-caching-proxy).

### From source

With the dependencies above installed (in-source builds are rejected):

```bash
mkdir -p build && cd build
cmake ..
make -j
ctest --output-on-failure
cd ..
./build/bin/webserver my_config
```

Start the server from the repository root, because relative paths in the config resolve against the working directory. For `/proxy`, also run `python3 docker/proxy_origin.py` in a second terminal.

### Try it

```bash
curl -i localhost:8080/health
curl -i localhost:8080/static/index.html
curl -i -X POST localhost:8080/api/Shoes -d '{"size": 10}'
curl -i localhost:8080/proxy/demo
```

### Coverage

```bash
(cd build && cmake -DCMAKE_BUILD_TYPE=Coverage .. && make coverage)
```

The report is written to `build/report/index.html`.

## Documentation

- [Architecture](docs/architecture.md): components, request lifecycle, concurrency, caching
- [Tradeoffs](docs/tradeoffs.md): design choices, their costs, and known limitations
- [Reference](docs/reference.md): configuration, routing, CRUD API, adding a handler
- [Deployment](docs/deployment.md): Docker images, persistent storage, proxy rollout, monitoring
