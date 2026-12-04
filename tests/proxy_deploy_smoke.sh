#!/usr/bin/env bash
set -euo pipefail

base_url=${1:?Usage: proxy_deploy_smoke.sh BASE_URL}
tmp_dir=$(mktemp -d)
record=
load_pid=
cleanup() {
  if [[ -n "$load_pid" ]]; then wait "$load_pid" || true; fi
  if [[ -n "$record" ]]; then curl -fsS -X DELETE "$record" >/dev/null || true; fi
  rm -rf "$tmp_dir"
}
trap cleanup EXIT

get() { curl -fsS --max-time 5 "$@"; }
key=$(basename "$tmp_dir")
get -D "$tmp_dir/first" "$base_url/proxy/demo?smoke=$key" > "$tmp_dir/body"
if grep -qi '^Age:' "$tmp_dir/first"; then
  echo "Expected the cold response to have no Age header" >&2
  exit 1
fi
get -D "$tmp_dir/second" "$base_url/proxy/demo?smoke=$key" | cmp "$tmp_dir/body"
origin_number() {
  awk 'tolower($1)=="x-origin-request:" { gsub("\r", "", $2); print $2 }' "$1"
}
first=$(origin_number "$tmp_dir/first")
test -n "$first"
test "$first" = "$(origin_number "$tmp_dir/second")"
grep -qi '^Age:' "$tmp_dir/second"

# Exercise independent cache keys while checking the existing routes.
seq 1 30 | xargs -P 10 -I '{}' curl -fsS --max-time 5 \
  "$base_url/proxy/demo?smoke=$key&item={}" > /dev/null &
load_pid=$!
test "$(get "$base_url/health")" = "OK"
get "$base_url/echo/smoke" | grep -Fq 'GET /echo/smoke'
get "$base_url/static/index.html" > "$tmp_dir/static"
test -s "$tmp_dir/static"
payload='{"smoke":"caching proxy"}'
entity=ProxySmoke${key//[^[:alnum:]]/}
id=$(get -H 'Content-Type: application/json' --data-binary "$payload" \
  "$base_url/api/$entity" | python3 -c 'import json,sys; print(json.load(sys.stdin)["id"])')
record="$base_url/api/$entity/$id"
test "$(get "$record")" = "$payload"
wait "$load_pid"
load_pid=
curl -fsS -X DELETE "$record" > /dev/null
record=
echo "Proxy miss/hit and static, echo, CRUD, and health smoke tests passed"
