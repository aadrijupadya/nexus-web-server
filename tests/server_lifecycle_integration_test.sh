#!/bin/bash
# Server lifecycle integration test.
# Covers the startup and shutdown paths the other integration scripts do
# not: malformed configs, a missing or out-of-range port, a port conflict,
# graceful shutdown on SIGTERM and SIGINT with the port freed afterwards,
# and the server surviving bad client behavior (a disconnect mid-request
# and oversized headers) and still serving afterwards.
# Does not repeat the WILL_FAIL startup tests in CMakeLists (missing
# arguments, missing config file, port 0).
# Usage: server_lifecycle_integration_test.sh [path to webserver binary]

set -u

WEBSERVER="$1"
HOST=127.0.0.1

# Pick a port at runtime so parallel runs and stray processes cannot collide
# with this test. LIFECYCLE_TEST_PORT overrides it for debugging.
if [[ -n "${LIFECYCLE_TEST_PORT:-}" ]]; then
  PORT="$LIFECYCLE_TEST_PORT"
else
  PORT="$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1]); s.close()')"
fi
if [[ -z "$PORT" ]]; then
  echo "FAIL: could not pick a free port"
  exit 1
fi

WORKDIR="$(mktemp -d)"
SERVER_PID=""
SERVER_LOG="${WORKDIR}/server.log"

cleanup() {
  if [[ -n "$SERVER_PID" ]]; then
    kill "$SERVER_PID" 2>/dev/null || true
    wait "$SERVER_PID" 2>/dev/null || true
  fi
  rm -rf "$WORKDIR"
}
trap cleanup EXIT

fail() {
  echo "FAIL: $1"
  echo "--- server log ---"
  cat "$SERVER_LOG" 2>/dev/null || true
  exit 1
}

# Wait until the server on $SERVER_PID serves an echoed request (up to ~5s).
# Checking the echoed request, not just any HTTP response, so a server that
# only returns errors does not count as ready.
wait_ready() {
  local i
  for i in $(seq 1 50); do
    if ! kill -0 "$SERVER_PID" 2>/dev/null; then
      fail "server exited during startup"
    fi
    if curl -s --max-time 1 "http://${HOST}:${PORT}/echo" | grep -q "GET /echo HTTP/1.1"; then
      return 0
    fi
    sleep 0.1
  done
  fail "server did not start serving on port $PORT"
}

# Start the server on the given config file, in the background.
start_server() {
  local config="$1"
  : > "$SERVER_LOG"
  "$WEBSERVER" "$config" > "$SERVER_LOG" 2>&1 &
  SERVER_PID=$!
  wait_ready
}

# Stop the server with the given signal and require a clean exit (code 0).
stop_server() {
  local signal="$1" i code
  kill "-$signal" "$SERVER_PID" 2>/dev/null
  for i in $(seq 1 50); do
    if ! kill -0 "$SERVER_PID" 2>/dev/null; then
      break
    fi
    sleep 0.1
  done
  if kill -0 "$SERVER_PID" 2>/dev/null; then
    fail "server did not exit after $signal"
  fi
  wait "$SERVER_PID" 2>/dev/null
  code=$?
  SERVER_PID=""
  if [[ "$code" -ne 0 ]]; then
    fail "server exit code after $signal was $code, expected 0"
  fi
  echo "PASS: server shut down cleanly on $signal (exit 0)"
}

# Run the server once against a bad config and require exit code exactly 1.
# A hang is a failure too: timeout reports 124, which is not 1.
expect_exit_1() {
  local name="$1" config="$2" code
  timeout 5 "$WEBSERVER" "$config" > "${WORKDIR}/bad.log" 2>&1
  code=$?
  if [[ "$code" -ne 1 ]]; then
    echo "FAIL: $name exited with $code, expected 1"
    cat "${WORKDIR}/bad.log"
    exit 1
  fi
  echo "PASS: $name rejected with exit 1"
}

# --- Startup failure cases -------------------------------------------------
MALFORMED="${WORKDIR}/malformed.conf"
printf 'port %s;\nlocation /echo {\n' "$PORT" > "$MALFORMED"
expect_exit_1 "malformed config (unclosed location block)" "$MALFORMED"

NO_PORT="${WORKDIR}/no_port.conf"
printf 'location /echo {\n    handler echo;\n}\n' > "$NO_PORT"
expect_exit_1 "config with no port" "$NO_PORT"

BIG_PORT="${WORKDIR}/big_port.conf"
printf 'port 99999;\n' > "$BIG_PORT"
expect_exit_1 "config with out-of-range port" "$BIG_PORT"

# --- Port conflict ----------------------------------------------------------
# The good config serves echo at / so the readiness checks have an echo
# route, and startup requires a configured "/" location.
GOOD_CONFIG="${WORKDIR}/good.conf"
printf 'port %s;\n\nlocation / {\n    handler echo;\n}\n' "$PORT" > "$GOOD_CONFIG"

start_server "$GOOD_CONFIG"
if ! grep -q "Server listening on port $PORT" "$SERVER_LOG"; then
  fail "startup log line missing"
fi
echo "PASS: server logged that it is listening on port $PORT"

timeout 5 "$WEBSERVER" "$GOOD_CONFIG" > "${WORKDIR}/conflict.log" 2>&1
code=$?
if [[ "$code" -ne 1 ]]; then
  fail "second server on a busy port exited with $code, expected 1"
fi
echo "PASS: second server on a busy port exited with code 1"

if ! curl -s --max-time 5 -o /dev/null "http://${HOST}:${PORT}/echo"; then
  fail "first server stopped serving after the port conflict"
fi
echo "PASS: first server kept serving after the port conflict"

# --- Survival after bad client behavior --------------------------------------
# A client that connects, sends a partial request, and disconnects.
exec 3<>"/dev/tcp/${HOST}/${PORT}" || fail "could not connect for partial request"
printf 'GET /partial HTTP/1.1\r\nHost: %s\r\n' "$HOST" >&3
exec 3>&- 3<&-

if ! curl -s --max-time 5 -o /dev/null "http://${HOST}:${PORT}/echo"; then
  fail "server stopped serving after a mid-request disconnect"
fi
echo "PASS: server kept serving after a mid-request disconnect"

# Oversized headers, then a normal request on a fresh connection.
BIG_REQ="${WORKDIR}/big_request.txt"
{
  printf 'GET / HTTP/1.1\r\nX-Pad: '
  head -c 9000 /dev/zero | tr '\0' 'a'
  printf '\r\n\r\n'
} > "$BIG_REQ"
exec 3<>"/dev/tcp/${HOST}/${PORT}" || fail "could not connect for oversized request"
cat "$BIG_REQ" >&3
timeout 5 cat <&3 > /dev/null || true
exec 3>&- 3<&-

if ! curl -s --max-time 5 "http://${HOST}:${PORT}/echo" | grep -q "GET /echo"; then
  fail "server stopped echoing after oversized headers"
fi
echo "PASS: server kept echoing after oversized headers"

# Echo with a query string comes back in the echoed request line.
if ! curl -s --max-time 5 "http://${HOST}:${PORT}/echo?foo=bar" | grep -q "GET /echo?foo=bar"; then
  fail "echo did not include the query string"
fi
echo "PASS: echo included the query string"

# --- Graceful shutdown and port release --------------------------------------
stop_server TERM
if ! grep -q "Server stopped" "$SERVER_LOG"; then
  fail "shutdown log line missing after SIGTERM"
fi
echo "PASS: server logged shutdown after SIGTERM"

# The port must be free again: a new server binds it and serves.
start_server "$GOOD_CONFIG"
if ! curl -s --max-time 5 -o /dev/null "http://${HOST}:${PORT}/echo"; then
  fail "new server could not serve on the freed port"
fi
echo "PASS: new server served on the freed port"

stop_server INT
if ! grep -q "Server stopped" "$SERVER_LOG"; then
  fail "shutdown log line missing after SIGINT"
fi
echo "PASS: server logged shutdown after SIGINT"

echo "server_lifecycle_integration_test: all checks passed"
exit 0
