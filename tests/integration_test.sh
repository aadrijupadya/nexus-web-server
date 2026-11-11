#!/bin/bash
# Integration test for the webserver.
# Starts the server on a test port with its own config, sends a raw GET
# request, and checks the echo response by parsing it (order-independent). Also checks that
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

# --- Case 1: echo of a normal GET request ----------------------------------
# Parse the response instead of comparing bytes, so the test does not depend
# on the order of the response headers.
REQ="${WORKDIR}/request.txt"
printf 'GET /integration-test HTTP/1.1\r\nHost: %s\r\nUser-Agent: integration-test\r\nAccept: */*\r\n\r\n' \
  "$HOST" > "$REQ"

RESPONSE="${WORKDIR}/response.txt"
send_request "$REQ" "$RESPONSE" || fail "could not connect to the server"

# Split the raw response at the first blank line (CRLF CRLF).
HEADER_END="$(python3 -c 'import sys; d = open(sys.argv[1], "rb").read(); i = d.find(b"\r\n\r\n"); print(i if i >= 0 else "")' "$RESPONSE")"
if [[ -z "$HEADER_END" ]]; then
  echo "FAIL: response has no header/body separator"
  od -c "$RESPONSE" | head -20
  failures=$((failures + 1))
else
  HEAD_FILE="${WORKDIR}/resp_head.txt"
  BODY_FILE="${WORKDIR}/resp_body.txt"
  head -c "$HEADER_END" "$RESPONSE" > "$HEAD_FILE"
  tail -c +"$((HEADER_END + 5))" "$RESPONSE" > "$BODY_FILE"

  # Extract a header value case-insensitively, stripping the CR.
  header_value() {
    grep -i "^$1:" "$HEAD_FILE" | head -n1 | cut -d: -f2- | sed 's/^[[:space:]]*//; s/\r$//'
  }

  check_failed=0
  note() { echo "FAIL: $1"; check_failed=1; }

  STATUS_LINE="$(head -n1 "$HEAD_FILE" | tr -d '\r')"
  [[ "$STATUS_LINE" == "HTTP/1.1 200 OK" ]] \
    || note "status line was '$STATUS_LINE', expected 'HTTP/1.1 200 OK'"

  CONTENT_TYPE="$(header_value Content-Type)"
  [[ "$CONTENT_TYPE" == "text/plain" ]] \
    || note "Content-Type was '$CONTENT_TYPE', expected 'text/plain'"

  CONTENT_LENGTH="$(header_value Content-Length)"
  BODY_SIZE="$(stat -c%s "$BODY_FILE")"
  [[ "$CONTENT_LENGTH" == "$BODY_SIZE" ]] \
    || note "Content-Length was '$CONTENT_LENGTH' but body is $BODY_SIZE bytes"

  CONNECTION="$(header_value Connection)"
  [[ "${CONNECTION,,}" == "close" ]] \
    || note "Connection was '$CONNECTION', expected 'close'"

  # The body is the reconstructed request: request line, then the headers
  # the client sent, ending with a blank line.
  cmp -s "$REQ" "$BODY_FILE" \
    || note "echo body did not match the request that was sent"

  if [[ "$check_failed" -eq 0 ]]; then
    echo "PASS: GET request echoed with correct status, headers, and body"
  else
    echo "--- actual response ---"
    od -c "$RESPONSE" | head -20
    failures=$((failures + 1))
  fi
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
