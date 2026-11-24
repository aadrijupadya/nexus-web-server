#!/bin/bash
# Promotes the current :latest server image to :release.
# Pulls :latest, smoke tests it (container port 80, same as the VM runs it),
# and if the echo check passes, retags it as :release and pushes. The VM
# tracks :release, so this is what makes a new build live.
# Usage: ./release_latest.sh   (PROJECT_ID defaults to git-good-511122)

set -euo pipefail

PROJECT_ID="${PROJECT_ID:-git-good-511122}"
IMAGE="gcr.io/${PROJECT_ID}/git-good"
CONTAINER="webserver-release-check"
HOST_PORT=18080

cleanup() {
  docker rm -f "$CONTAINER" > /dev/null 2>&1 || true
}
trap cleanup EXIT

echo "Pulling ${IMAGE}:latest"
docker pull "${IMAGE}:latest"

echo "Starting smoke-test container on port ${HOST_PORT}"
cleanup
docker run -d --name "$CONTAINER" -p "${HOST_PORT}:80" "${IMAGE}:latest" > /dev/null

# Wait for the server to accept connections (up to ~10 seconds).
ready=0
for _ in $(seq 1 50); do
  if curl -s -o /dev/null "http://127.0.0.1:${HOST_PORT}/"; then
    ready=1
    break
  fi
  sleep 0.2
done
if [[ "$ready" -ne 1 ]]; then
  echo "ERROR: server did not respond on port ${HOST_PORT}" >&2
  docker logs "$CONTAINER" || true
  exit 1
fi

echo "Verifying echo response"
RESPONSE="$(curl -s -i "http://127.0.0.1:${HOST_PORT}/echo/release-check")"
echo "$RESPONSE" | grep -q "200 OK" || {
  echo "ERROR: expected a 200 response, got:" >&2
  echo "$RESPONSE" >&2
  exit 1
}
echo "$RESPONSE" | grep -q "GET /echo/release-check" || {
  echo "ERROR: response body did not echo the request, got:" >&2
  echo "$RESPONSE" >&2
  exit 1
}
echo "Smoke test passed"

echo "Tagging and pushing ${IMAGE}:release"
docker tag "${IMAGE}:latest" "${IMAGE}:release"
docker push "${IMAGE}:release"

echo "Released ${IMAGE}:release"
