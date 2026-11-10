#!/bin/bash
# Integration test for the webserver.
# Starts the server on a test port with its own config, sends a raw GET
# request, and checks the response is a byte-exact echo. Also checks that
# oversized headers get the connection closed with no response.
# Exits nonzero if any check fails.
# Usage: integration_test.sh [path to webserver binary] (CTest passes it in)

set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BINARY="${1:-${SCRIPT_DIR}/../build/bin/webserver}"
PORT=18099
HOST=127.0.0.1

if [[ ! -x "$BINARY" ]]; then
  echo "FAIL: webserver binary not found or not executable: $BINARY"
  exit 1
fi

WORKDIR="$(mktemp -d)"
CONFIG="${WORKDIR}/test_config"
# Startup requires a configured "/" location; echo there keeps the
# byte-exact echo checks working.
printf 'port %s;\n\nlocation / {\n    handler echo;\n}\n' "$PORT" > "$CONFIG"

SERVER_LOG="${WORKDIR}/server.log"
"$BINARY" "$CONFIG" > "$SERVER_LOG" 2>&1 &
SERVER_PID=$!

# Kill the server and remove the temp dir no matter how the script exits,
# so a failed run does not leave an orphaned server holding the test port.
cleanup() {
  kill "$SERVER_PID" 2>/dev/null
  wait "$SERVER_PID" 2>/dev/null
  rm -rf "$WORKDIR"
}
trap cleanup EXIT

fail() {
  echo "FAIL: $1"
  echo "--- server log ---"
  cat "$SERVER_LOG"
  exit 1
}

# Wait for the server to accept connections (up to ~5 seconds).
ready=0
for _ in $(seq 1 25); do
  if ! kill -0 "$SERVER_PID" 2>/dev/null; then
    fail "server exited during startup"
  fi
  if (exec 3<>"/dev/tcp/${HOST}/${PORT}") 2>/dev/null; then
    exec 3>&- 3<&-
    ready=1
    break
  fi
  sleep 0.2
done
[[ "$ready" -eq 1 ]] || fail "server did not start listening on port $PORT"

# Send the file $1 over a fresh connection and store the raw response in $2.
send_request() {
  local request_file="$1" response_file="$2"
  exec 3<>"/dev/tcp/${HOST}/${PORT}" || return 1
  cat "$request_file" >&3
  timeout 5 cat <&3 > "$response_file" || true
  exec 3>&- 3<&-
}

failures=0

# --- Case 1: byte-exact echo of a normal GET request -----------------------
REQ="${WORKDIR}/request.txt"
printf 'GET /integration-test HTTP/1.1\r\nHost: %s\r\nUser-Agent: integration-test\r\nAccept: */*\r\n\r\n' \
  "$HOST" > "$REQ"
REQ_SIZE="$(stat -c%s "$REQ")"

EXPECTED="${WORKDIR}/expected.txt"
printf 'HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %s\r\nConnection: close\r\n\r\n' \
  "$REQ_SIZE" > "$EXPECTED"
cat "$REQ" >> "$EXPECTED"

RESPONSE="${WORKDIR}/response.txt"
send_request "$REQ" "$RESPONSE" || fail "could not connect to the server"

if cmp -s "$EXPECTED" "$RESPONSE"; then
  echo "PASS: GET request echoed byte for byte with correct headers"
else
  echo "FAIL: response did not match the expected echo"
  echo "--- expected ---"
  od -c "$EXPECTED" | head -20
  echo "--- actual ---"
  od -c "$RESPONSE" | head -20
  failures=$((failures + 1))
fi

# --- Case 2: oversized headers are dropped ----------------------------------
BIG_REQ="${WORKDIR}/big_request.txt"
{
  printf 'GET / HTTP/1.1\r\nX-Pad: '
  head -c 9000 /dev/zero | tr '\0' 'a'
  printf '\r\n\r\n'
} > "$BIG_REQ"

BIG_RESPONSE="${WORKDIR}/big_response.txt"
send_request "$BIG_REQ" "$BIG_RESPONSE" || fail "could not connect to the server"

if [[ ! -s "$BIG_RESPONSE" ]]; then
  echo "PASS: oversized headers closed the connection with no response"
else
  echo "FAIL: oversized headers should get no response, got $(stat -c%s "$BIG_RESPONSE") bytes"
  failures=$((failures + 1))
fi

# --- Verdict (cleanup runs through the EXIT trap) ----------------------------
if [[ "$failures" -ne 0 ]]; then
  echo "integration_test: $failures check(s) failed"
  exit 1
fi

echo "integration_test: all checks passed"
exit 0
