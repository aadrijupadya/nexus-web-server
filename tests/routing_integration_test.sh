#!/bin/bash
set -euo pipefail

WEBSERVER="$1"
PORT=19099

CONFIG=$(mktemp)
LOG=$(mktemp)
SERVER_PID=""

cleanup() {
    if [ -n "$SERVER_PID" ]; then
        kill "$SERVER_PID" 2>/dev/null || true
        wait "$SERVER_PID" 2>/dev/null || true
    fi
    rm -f "$CONFIG" "$LOG"
}
trap cleanup EXIT

cat > "$CONFIG" <<CONFIG_EOF
port $PORT;

location /echo {
    handler echo;
}

location /debug {
    handler echo;
}

location /health {
    handler health;
}

location / {
    handler not_found;
}
CONFIG_EOF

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

    if curl -s --max-time 1 -o /dev/null "http://127.0.0.1:$PORT/echo"; then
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

check_status() {
    local path="$1"
    local expected="$2"
    local actual

    actual=$(curl -s --max-time 5 -o /dev/null \
        -w '%{http_code}' "http://127.0.0.1:$PORT$path")

    if [ "$actual" != "$expected" ]; then
        echo "FAIL: $path expected $expected, got $actual"
        cat "$LOG"
        exit 1
    fi

    echo "PASS: $path -> $actual"
}

check_status /echo 200
check_status /debug 200
check_status /missing 404
check_status /echo/hello 200
# Literal prefix matching (Assignment 6 team plan): /echo2 matches /echo.
check_status /echo2 200

# Health check: 200 with body exactly "OK".
HEALTH_BODY=$(curl -s --max-time 5 "http://127.0.0.1:$PORT/health")
if [ "$HEALTH_BODY" != "OK" ]; then
    echo "FAIL: /health body was '$HEALTH_BODY', expected 'OK'"
    cat "$LOG"
    exit 1
fi
echo "PASS: /health -> OK"

# Malformed HTTP gets 400 Bad Request instead of a silent close.
BAD_STATUS=$(printf 'GARBAGE NOT A REQUEST\r\n\r\n' \
    | timeout 5 nc -q 2 127.0.0.1 "$PORT" | head -n1 | tr -d '\r' || true)
if [ "$BAD_STATUS" != "HTTP/1.1 400 Bad Request" ]; then
    echo "FAIL: malformed request got '$BAD_STATUS', expected 400"
    cat "$LOG"
    exit 1
fi
echo "PASS: malformed request -> 400"

# Every response gets one machine-parsable [ResponseMetrics] line.
check_metrics_line() {
    local pattern="$1"
    if ! grep -Eq "$pattern" "$LOG"; then
        echo "FAIL: no log line matching: $pattern"
        cat "$LOG"
        exit 1
    fi
    echo "PASS: log has $pattern"
}
check_metrics_line '\[ResponseMetrics\] code=200 path=/health ip=127\.0\.0\.1 handler=HealthHandler latency_ms=[0-9]+\.[0-9]'
check_metrics_line '\[ResponseMetrics\] code=404 path=/missing ip=127\.0\.0\.1 handler=NotFoundHandler'
check_metrics_line '\[ResponseMetrics\] code=200 path=/echo ip=127\.0\.0\.1 handler=EchoHandler'
check_metrics_line '\[ResponseMetrics\] code=400 path=- ip=127\.0\.0\.1 handler=None'

echo "All routing integration checks passed."
