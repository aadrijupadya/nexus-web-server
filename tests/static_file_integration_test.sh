#!/bin/bash
# Integration test for static file serving.
# Starts the real server with /echo, /static and /assets locations, then
# checks status codes, Content-Type headers and bodies over real HTTP,
# including a missing file (404) and a path-traversal attempt (404).
# Usage: static_file_integration_test.sh [path to webserver binary]

set -euo pipefail

WEBSERVER="$1"
PORT=19199

WORKDIR=$(mktemp -d)
WWW="$WORKDIR/www"
WWW2="$WORKDIR/www2"
mkdir -p "$WWW" "$WWW2"
echo '<html><body>static home</body></html>' > "$WWW/index.html"
printf 'hello from a text file\n' > "$WWW/hello.txt"
printf '\xff\xd8\xff\xe0 fake jpeg bytes' > "$WWW/photo.jpg"
printf 'PK\x03\x04 fake zip bytes' > "$WWW/data.zip"
printf 'second root file\n' > "$WWW2/other.txt"
printf 'top secret\n' > "$WORKDIR/secret.txt"

CONFIG="$WORKDIR/config"
LOG="$WORKDIR/server.log"
SERVER_PID=""

cleanup() {
    if [ -n "$SERVER_PID" ]; then
        kill "$SERVER_PID" 2>/dev/null || true
        wait "$SERVER_PID" 2>/dev/null || true
    fi
    rm -rf "$WORKDIR"
}
trap cleanup EXIT

cat > "$CONFIG" <<CONFIG_EOF
port $PORT;

location /echo {
    handler echo;
}

location /static {
    handler static;
    root $WWW;
}

location /assets {
    handler static;
    root $WWW2;
}

location / {
    handler not_found;
}
CONFIG_EOF

"$WEBSERVER" "$CONFIG" > "$LOG" 2>&1 &
SERVER_PID=$!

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

fail() {
    echo "FAIL: $1"
    cat "$LOG"
    exit 1
}

check() {
    # check <path> <expected status> <expected content-type or "-"> <expected body substring or "-">
    local path="$1" expected_status="$2" expected_type="$3" expected_body="$4"
    local response status type
    response=$(curl -s --max-time 5 --path-as-is -D - "http://127.0.0.1:$PORT$path")
    status=$(printf '%s' "$response" | head -1)
    type=$(printf '%s' "$response" | grep -i '^Content-Type:' | tr -d '\r' || true)

    case "$status" in
        *"$expected_status"*) ;;
        *) fail "$path expected status $expected_status, got: $status" ;;
    esac
    if [ "$expected_type" != "-" ]; then
        case "$type" in
            *"$expected_type"*) ;;
            *) fail "$path expected Content-Type $expected_type, got: $type" ;;
        esac
    fi
    if [ "$expected_body" != "-" ]; then
        case "$response" in
            *"$expected_body"*) ;;
            *) fail "$path expected body to contain: $expected_body" ;;
        esac
    fi
    echo "PASS: $path -> $status ($type)"
}

check /echo 200 "text/plain" "/echo"
check /static/index.html 200 "text/html" "static home"
check /static/ 200 "text/html" "static home"
check /static/hello.txt 200 "text/plain" "hello from a text file"
check /static/photo.jpg 200 "image/jpeg" -
check /static/data.zip 200 "application/zip" -
check /assets/other.txt 200 "text/plain" "second root file"
check /static/missing.txt 404 - -
check /static/../secret.txt 404 - -
check /static/%2e%2e/secret.txt 404 - -
check /unconfigured 404 - -

# The traversal attempts must never leak the secret file's contents.
if curl -s --max-time 5 --path-as-is "http://127.0.0.1:$PORT/static/../secret.txt" | grep -q "top secret"; then
    fail "path traversal leaked secret.txt"
fi

echo "All static file integration checks passed."
