# HTTP session tests

Run in the development environment with Boost and GoogleTest installed:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

CTest discovers each GoogleTest case separately. The tests use loopback sockets
on automatically assigned ports; no running server is needed. Each test has a
10-second timeout.

Coverage includes response status, required headers, exact raw request bytes,
fragmented requests and delimiters, requests larger than the read buffer,
the 8 KB header boundary, oversized unfinished headers, and client disconnects.

## Integration test

`integration_test.sh` is registered with CTest as `integration_test` and runs
as part of the same `ctest` command. It starts the built `webserver` on a
test port and checks the echo response over a real socket connection. It can
also be run by itself:

```sh
tests/integration_test.sh build/bin/webserver
```

To use the project's Docker development environment from the repository root:

```sh
docker build -t git-good:base -f docker/base.Dockerfile .
docker run --rm -v "$PWD":/project:ro git-good:base bash -c \
  'cmake -S /project -B /tmp/build && cmake --build /tmp/build && ctest --test-dir /tmp/build --output-on-failure'
```

## CRUD tests

- `file_crud_store_test` and `fake_crud_store_test` cover the storage layer.
- `crud_handler_test` runs `CrudHandler` against `FakeCrudStore`, so it never
  touches the disk. It covers each operation and the error responses listed
  in [docs/reference.md](../docs/reference.md#crud-api).
- `crud_integration_test.sh` starts the built `webserver` with a `crud`
  location at `/api` and a temporary `data_path`. It creates a record, reads
  it back and checks the JSON, deletes it, and checks that it now returns 404
  and that the file under `data_path` is gone. The temporary directory is
  removed when the test exits.

Run just the CRUD tests:

```sh
ctest --test-dir build -R '[Cc]rud' --output-on-failure
```

Or run the integration test by itself:

```sh
tests/crud_integration_test.sh build/bin/webserver
```
