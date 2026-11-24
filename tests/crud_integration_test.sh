#!/bin/bash
# Starts the real webserver with a crud location and checks that a record
# survives a process restart and can be retrieved and deleted.
set -euo pipefail

WEBSERVER="$1"
PORT=19299

CONFIG=$(mktemp)
LOG=$(mktemp)
BODY=$(mktemp)
DATA_DIR=$(mktemp -d)
SERVER_PID=""

cleanup() {
    if [ -n "$SERVER_PID" ]; then
        kill "$SERVER_PID" 2>/dev/null || true
        wait "$SERVER_PID" 2>/dev/null || true
    fi
    rm -f "$CONFIG" "$LOG" "$BODY"
    rm -rf "$DATA_DIR"
}
trap cleanup EXIT

cat > "$CONFIG" <<CONFIG_EOF
port $PORT;

location /api {
    handler crud;
    data_path $DATA_DIR;
}

location / {
    handler not_found;
}
CONFIG_EOF

start_server() {
    "$WEBSERVER" "$CONFIG" > "$LOG" 2>&1 &
    SERVER_PID=$!

    # Wait until the server accepts connections.
    READY=0
    for i in $(seq 1 50); do
        if ! kill -0 "$SERVER_PID" 2>/dev/null; then
            echo "Webserver exited unexpectedly:"
            cat "$LOG"
            exit 1
        fi

        if curl -s --max-time 1 -o /dev/null "http://127.0.0.1:$PORT/"; then
            READY=1
            break
        fi
        sleep 0.1
    done

    if [ "$READY" -ne 1 ]; then
        echo "Webserver failed to start:"
        cat "$LOG"
        exit 1
    fi
}

start_server

fail() {
    echo "FAIL: $1"
    cat "$LOG"
    exit 1
}

# Sends one request and writes the response body to $BODY.
# Usage: send METHOD PATH [JSON_BODY]; prints the status code.
send() {
    local method="$1"
    local path="$2"
    local args=(-s --max-time 5 -o "$BODY" -w '%{http_code}' -X "$method")

    if [ $# -ge 3 ]; then
        args+=(-H 'Content-Type: application/json' --data-binary "$3")
    fi
    # On a connection error curl prints 000, which expect reports below.
    curl "${args[@]}" "http://127.0.0.1:$PORT$path" || true
}

# Checks the status code, and the exact body if one is given.
expect() {
    local what="$1"
    local actual_status="$2"
    local expected_status="$3"

    if [ "$actual_status" != "$expected_status" ]; then
        fail "$what: expected status $expected_status, got $actual_status"
    fi
    if [ $# -ge 4 ] && [ "$(cat "$BODY")" != "$4" ]; then
        fail "$what: expected body '$4', got '$(cat "$BODY")'"
    fi
    echo "PASS: $what -> $actual_status"
}

SHOE='{"name": "runner", "size": 10}'

# Create
STATUS=$(send POST /api/Shoes "$SHOE")
expect "create shoe" "$STATUS" 201
ID=$(sed -n 's/^{"id": \([0-9][0-9]*\)}$/\1/p' "$BODY")
if [ -z "$ID" ]; then
    fail "create shoe: no id in response '$(cat "$BODY")'"
fi

# The record is written to <data_path>/<entity>/<id>.
if [ "$(cat "$DATA_DIR/Shoes/$ID")" != "$SHOE" ]; then
    fail "create shoe: $DATA_DIR/Shoes/$ID does not hold the posted JSON"
fi
echo "PASS: record stored at data_path/Shoes/$ID"

# Retrieve and verify the JSON is what was posted
STATUS=$(send GET "/api/Shoes/$ID")
expect "get shoe $ID" "$STATUS" 200 "$SHOE"

STATUS=$(send GET /api/Shoes)
expect "list shoes" "$STATUS" 200 "[$ID]"

# Restart the server using the same data_path and retrieve the same record.
kill "$SERVER_PID"
wait "$SERVER_PID"
SERVER_PID=""
start_server
STATUS=$(send GET "/api/Shoes/$ID")
expect "get shoe $ID after restart" "$STATUS" 200 "$SHOE"

# Delete
STATUS=$(send DELETE "/api/Shoes/$ID")
expect "delete shoe $ID" "$STATUS" 204

# The deleted record can no longer be retrieved
STATUS=$(send GET "/api/Shoes/$ID")
expect "get deleted shoe $ID" "$STATUS" 404 '{"error": "not found"}'

STATUS=$(send GET /api/Shoes)
expect "list shoes after delete" "$STATUS" 200 "[]"

if [ -e "$DATA_DIR/Shoes/$ID" ]; then
    fail "delete shoe: $DATA_DIR/Shoes/$ID still exists"
fi
echo "PASS: record removed from data_path"

echo "All CRUD integration checks passed."
