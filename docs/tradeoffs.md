# Tradeoffs

Each entry states what the code does, what it buys, and what it costs. The reasons are inferred from the code, not from recorded design discussions.

## Networking and concurrency

| Choice | Benefit | Cost | Revisit when |
| --- | --- | --- | --- |
| One request per connection | Simple session lifecycle | A new TCP handshake per request | Clients make many small requests |
| A thread per request (`std::async`) | Slow handlers do not block the event loop | No cap on threads; load spikes can exhaust resources | Concurrency grows: use a fixed pool |
| One event loop thread | No locking in connection code | I/O is limited to one core | Reads and writes become the bottleneck |
| Proxy fetch blocks its request thread | Straight-line handler interface | A slow origin ties up threads, bounded by `max_inflight` and the timeout | The handler interface becomes asynchronous |

## Routing and handlers

| Choice | Benefit | Cost |
| --- | --- | --- |
| Literal prefix matching | Small, predictable router | `/echo2` matches `/echo`; `static`, `crud` and the proxy each add their own segment check |
| Handlers built once at startup | Config errors surface before listening | Changing config needs a restart |
| Handlers added in a central factory | One place to read | A new type means editing the factory and `CMakeLists.txt` |

## Static files and CRUD storage

| Choice | Benefit | Cost |
| --- | --- | --- |
| Whole file read into memory | Simple response building | Memory grows with file size and concurrency |
| Path check, then open | Blocks `..` and symlink escapes | Assumes no untrusted user modifies the served directory in between |
| One file per record, no database | No extra service; data is easy to inspect | No queries or transactions; one server instance only |
| One mutex per store | Safe ID allocation | All CRUD operations on a location run one at a time |
| Writes truncate in place | Minimal code | A crash mid-write can leave a partial record; write-then-rename would avoid it |
| Lowest free ID reused | Compact IDs | An old reference can point to a new record; `POST` scans the entity directory |

## Caching proxy

| Choice | Benefit | Cost |
| --- | --- | --- |
| In-memory cache | Fast, no dependencies | Lost on restart; not shared between instances |
| Conservative cache policy | Avoids serving private or mismatched responses | Lower hit ratio: any `Vary` response or unknown directive is not cached |
| No revalidation | Less protocol handling | Expired entries are refetched in full |
| No request coalescing | No waiting between requests | Concurrent misses for one key all reach the origin |
| Fail fast at `max_inflight` | Bounded load on origin and server | Clients see 503 under bursts |
| New origin connection per fetch | No pool to manage | Extra latency on every miss |

## Build and operations

| Choice | Benefit | Cost |
| --- | --- | --- |
| Static linking | Small runtime image without Boost | Library fixes require a rebuild |
| Tests run inside the image build | A failing test cannot ship | Slower builds |
| Metrics parsed from log lines | No metrics library or agent in the server | Changing the log format breaks the dashboards |

## Known limitations

- No TLS in the server or the proxy's origin connection.
- No authentication, so anyone who can reach a `crud` route can read and delete data.
- No timeout on client reads, so an idle or slow client holds its connection open.
- Requests over the header or body limit are disconnected without an error response.
- `echo` reflects all request headers, including cookies.
- Two origin clients exist (`upstream_http_client.cc` and `proxy_origin_fetch.cc`); only the second is used, so one should be removed or the two merged.
