# Deployment

## Images and releases

`docker/Dockerfile` builds in the `git-good:base` image and runs cmake, make, and ctest, so a failing test fails the image build. It then copies the `webserver` binary, `docker_config`, `www/`, and `www2/` into a slim image that runs `./webserver docker_config` on port 80. Any static directory referenced in `docker_config` must also be `COPY`ed in `docker/Dockerfile`.

Cloud Build (`docker/cloudbuild.yaml`) builds, tests, and reports coverage after each merge to `main`. `release_latest.sh` smoke tests the `:latest` image and promotes it to `:release`.

## Compute Engine CRUD storage

Attach a zonal 10 GB Balanced Persistent Disk named `webserver-storage` to
`git-good-vm` in `us-west1-b`, with no snapshot schedule and automatic
deletion disabled. On this Ubuntu VM, mount the ext4 disk by UUID at
`/mnt/storage` via `/etc/fstab`. Give the `web-server` Docker container a
read/write bind mount from `/mnt/storage` on the host to `/mnt/storage` in
the container. The `/api` handler writes to `/mnt/storage/crud`. Preserve
the container's `127.0.0.1:8080:80` port binding for Nginx and its
`unless-stopped` restart policy.

In a shell with access to the deployed server, set `BASE_URL` to the server's
HTTP URL. Run the following in the same shell so the record ID survives both
restarts.

```bash
entity="Assignment8Persistence-$(date +%s)"
payload='{"assignment":8,"check":"persistent-disk"}'
created=$(curl -fsS -H 'Content-Type: application/json' \
    --data-binary "$payload" "$BASE_URL/api/$entity")
id=$(printf '%s' "$created" | python3 -c 'import json,sys; print(json.load(sys.stdin)["id"])')
record="$BASE_URL/api/$entity/$id"
```

Compare the response to the original payload before restarting anything, after
restarting the webserver container, and again after restarting the VM. Wait for
the HTTP service to come back before each check.

```bash
actual=$(curl -fsS "$record") && test "$actual" = "$payload"
```

On the VM, confirm with `docker inspect` that the webserver container has a
read/write mount at `/mnt/storage`. After both checks pass, remove the test
record with `curl -fsS -X DELETE "$record"`.

## Deploying the caching proxy

On the Compute Engine VM, the web image reads `docker_config` and forwards
`/proxy` to the `proxy-origin` service over the Compose network. Only the
web server is exposed to Nginx on `127.0.0.1:8080`. The origin is a demo
fixture serving public responses with a 60-second freshness lifetime. The
proxy supports GET, keeps query strings in the cache key, rejects Cookie or
Authorization requests with 403, and bypasses the cache for requests such as
Range. To turn caching off for this route, set `cache_max_bytes 0;`.

Cloud Build produces the web and origin images. After a successful build,
save both image digests from that build in `docker/proxy-release.env` on
the VM. Replace the digest placeholders with real values.

```dotenv
WEB_IMAGE=gcr.io/git-good-511122/git-good@sha256:WEB_DIGEST
ORIGIN_IMAGE=gcr.io/git-good-511122/git-good-origin@sha256:ORIGIN_DIGEST
```

From the repository root, pull both images before stopping the original
container. On the first migration, disable its restart policy before
stopping it so it cannot retake port 8080 after a reboot. Keep the old
container for rollback and preserve the existing `/mnt/storage` mount.

```bash
docker compose --env-file docker/proxy-release.env -f docker/proxy-compose.yaml pull
docker update --restart=no web-server
docker stop web-server
docker compose --env-file docker/proxy-release.env -f docker/proxy-compose.yaml up -d
bash tests/proxy_deploy_smoke.sh http://127.0.0.1:8080
```

Compose waits for the origin health check before starting the web service.
The smoke check verifies that a cold response has no `Age` header and that
a hit includes one and reuses the origin request number. It also checks
static, echo, CRUD, and health under proxy load.

For a first-migration rollback, use the same env file for `down`, since
Compose resolves both image values even when removing containers. Restore
the original container and restart policy.

```bash
docker compose --env-file docker/proxy-release.env -f docker/proxy-compose.yaml down
docker start web-server
docker update --restart=unless-stopped web-server
```

For subsequent rollbacks, put both previous tested digests in
`docker/proxy-release.env` and rerun Compose with that file. Both rollback
procedures preserve the CRUD bind mount.

For local development, run `python3 docker/proxy_origin.py` in one terminal
and `./build/bin/webserver my_config` in another. Send requests to
`http://127.0.0.1:8080/proxy/demo`.

## Cloud Monitoring

Use the VM's existing Cloud Logging collector for the web container's stdout.
Confirm that the collector includes the Compose web service, since its container
name differs from the original standalone container. The metric definitions
expect each stdout line in `textPayload`.

Create the metrics before sending test traffic to the deployment. Run these
commands from the repository root with `PROJECT_ID` set to the team's project.

```bash
for metric in requests upstream evictions; do
  gcloud logging metrics create "git_good_proxy_${metric}" \
    --project "$PROJECT_ID" \
    --config-from-file "docker/monitoring/proxy-${metric}.yaml"
done
gcloud monitoring dashboards create --project "$PROJECT_ID" \
  --config-from-file docker/monitoring/proxy-dashboard.json
```

Use `gcloud logging metrics update` to apply changes to existing
definitions. In Logs Explorer, search for
`resource.type="gce_instance" AND textPayload:"[CacheMetrics]"` after the
smoke test. The cache hit ratio uses
`HIT / (HIT + MISS)`. The numerator's `or 0 * ...` uses the miss series
to display zero when there are misses and Cloud Monitoring has no hit
series for that window. The latency chart only samples attempted origin
requests, and the eviction chart sums capacity evictions over five minutes.
Generate more than 128 distinct fresh cache keys to exercise evictions with
the deploy configuration.
