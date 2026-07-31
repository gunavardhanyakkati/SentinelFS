# Milestones

Realistic delivery order for SentinelFS. **Milestone 0 is complete** when the repo structure, attribution, and Docker Compose cluster are working.

| # | Milestone | Status | Duration |
|---|-----------|--------|----------|
| 0 | Foundation — repo structure, attribution, Docker Compose | **Complete** | 4–6 days |
| 1 | Enhanced storage — metadata, re-replication, metrics | **Complete** | 5–7 days |
| 2 | Linux sync client + delta sync | **Complete** | 8–12 days |
| 3 | Dedup + versioning + conflicts | **Complete** | 7–10 days |
| 4 | Local cache + compression + hardening | **Complete** | 5–7 days |
| 5 | Kubernetes + full observability | **Complete** | 5–8 days |
| 6 | MCP server + agentic layer | **Complete** | 7–10 days |
| 7 | Benchmarks, demos, final documentation | **Complete** | 5–7 days |

## Milestone 0 — Foundation (this milestone)

### Goals

- [x] Clone and vendor [dhruv7539/distributed-file-storage](https://github.com/dhruv7539/distributed-file-storage) under `layer1/base-storage/`
- [x] Create SentinelFS directory layout for Layers 1–3
- [x] Document inherited vs new code
- [x] Add Docker Compose for single-node and multi-node clusters
- [ ] Verify cluster runs locally via Docker (requires Docker Desktop on Windows)

### Deliverables

| Artifact | Location |
|----------|----------|
| Root README | `README.md` |
| Attribution | `ATTRIBUTION.md` |
| Architecture | `docs/ARCHITECTURE.md` |
| Inherited vs new | `docs/INHERITED_VS_NEW.md` |
| Docker Compose | `docker-compose.yml` |
| Layer 1 Docker build | `deploy/docker/Dockerfile.layer1` |
| Cluster configs | `deploy/docker/config/` |

### How to verify Milestone 0

```bash
# From repo root
docker compose --profile single-node up --build

# In another terminal
docker compose run --rm cli dfs_cli ls /
docker compose run --rm cli dfs_cli write /test.txt "hello sentinel"
docker compose run --rm cli dfs_cli read /test.txt
```

For the full 3+3 cluster:

```bash
docker compose --profile cluster up --build
```

## Milestone 1 — Enhanced Storage Layer

- [x] Enrich metadata schema (owner, permissions, versions, checksum, dedup ref count)
- [x] Active re-replication when a chunk server dies
- [x] Prometheus metrics endpoint from Layer 1 components
- [x] Configurable chunk size (8 MB default for delta sync)

See [layer1/enhancements/README.md](../layer1/enhancements/README.md) for build and verification steps.

## Milestone 2 — Sync Client + Delta Sync

- [x] C++ inotify daemon (`sentinelfs_sync_daemon`)
- [x] Full file sync, then chunk-level delta sync (SHA-256 per chunk)
- [x] Offline change queue (JSON persistence)
- [x] Bandwidth measurement (full vs delta in logs)

See [layer2/README.md](../layer2/README.md) for build and demo steps.

## Milestone 3 — Dedup + Versioning + Conflicts

- SHA-256 content-addressable chunks
- Version list and restore
- Conflict copy naming for concurrent offline edits

## Milestone 4 — Cache + Compression

- Client LRU cache with hit-rate metrics
- zstd chunk compression
- Recovery demo scripts

## Milestone 5 — Kubernetes + Observability

- StatefulSets, Deployments, PVs
- Complete Prometheus metrics
- Optional Grafana dashboards

## Milestone 6 — MCP + Agents

- MCP server with operational tools
- Storage Health, Failure Diagnosis, Capacity Planning agents
- Natural-language CLI or thin web UI

## Milestone 7 — Polish

- Benchmarks with published numbers
- Demo scripts for all major scenarios
- Architecture decision records

**Rewritten resume bullets (honest + optimized for an Associate Software Engineering Intern role at Nasuni)**

Use these instead. They stay strictly truthful to the actual scope (small-scale prototype, localhost/micro-benchmarks) while emphasizing the technical depth that matters for a storage systems intern interview.

- Built SentinelFS, a Linux-native distributed file synchronization prototype in C++ with a GFS-inspired storage core, Raft consensus, continuous inotify-based change detection, delta transfers, and basic failure recovery.

- Designed and implemented a multi-layer architecture (distributed storage → sync engine → MCP-based agents), containerized it with Kubernetes, and instrumented it with Prometheus to measure throughput, latency, and resource usage.

- Implemented content-addressable chunking with deduplication, version history, conflict resolution, and a local LRU cache; measured ~1,075 ops/sec (mixed 4 KB reads/writes), up to 6,800× compression on repetitive data with Zstd, full write-bypass on duplicates, and ~44× read speedup from the LRU cache (53 ms → 1.2 ms).

- Exposed cluster operations through MCP tools and built simple agents for health checks, failure analysis, and capacity planning, enabling natural-language interaction with the storage prototype.

### Why these work better
- Removes every overclaim (“enterprise platform”, “real workloads”, “measured gains in recovery time”, etc.).
- Keeps the concrete technical work that an interviewer will actually care about: C++, Raft, GFS-style design, inotify, content-addressable storage, dedup, caching, Kubernetes, Prometheus.
- Puts the real numbers you have (from your own report) so you can defend them instead of being caught exaggerating.
- Still shows systems thinking, measurement discipline, and modern tooling — exactly what gets an intern noticed at a company like Nasuni.

Copy-paste these. In the interview, lead with what you actually built and the limitations you understand; that honesty + technical substance is what gets selected.
