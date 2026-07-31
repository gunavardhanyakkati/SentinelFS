# Inherited vs New Code

This document maps every major directory to its origin so reviewers can see what SentinelFS inherited and what was built for this project.

## Legend

| Tag | Meaning |
|-----|---------|
| **INHERITED** | Copied from upstream with minimal or no changes |
| **NEW** | Original SentinelFS code |
| **PLANNED** | Scaffolded; implementation in a future milestone |

## Directory map

| Path | Status | Notes |
|------|--------|-------|
| `layer1/base-storage/` | **INHERITED** | Full upstream tree from [dhruv7539/distributed-file-storage](https://github.com/dhruv7539/distributed-file-storage) @ `dd3ff2f` |
| `layer1/enhancements/` | **NEW** | Rich metadata, re-replication, metrics (M1) |
| `layer2/daemon/` | **NEW** | inotify sync daemon (M2) |
| `layer2/sync/` | **NEW** | Delta synchronization (M2) |
| `layer2/dedup/` | **PLANNED** | Content-addressable dedup (M3) |
| `layer2/versioning/` | **PLANNED** | Version history (M3) |
| `layer2/conflicts/` | **PLANNED** | Conflict copies (M3) |
| `layer2/cache/` | **PLANNED** | LRU client cache (M4) |
| `layer2/compression/` | **PLANNED** | zstd compression (M4) |
| `layer3/mcp-server/` | **PLANNED** | MCP tools (M6) |
| `layer3/agents/` | **PLANNED** | Health, failure, capacity agents (M6) |
| `layer3/cli/` | **PLANNED** | NL ops interface (M6) |
| `deploy/docker/` | **NEW** | Docker Compose, Dockerfile, docker configs (M0) |
| `deploy/kubernetes/` | **PLANNED** | K8s manifests (M5) |
| `deploy/prometheus/` | **PLANNED** | Scrape configs, dashboards (M5) |
| `scripts/` | **NEW** | SentinelFS wrapper scripts (M0) |
| `docs/` | **NEW** | Architecture, milestones, attribution (M0) |
| `benchmarks/` | **PLANNED** | Cross-layer benchmarks (M7) |

## Upstream file inventory (`layer1/base-storage/`)

All paths below are **INHERITED** unless explicitly patched in a future milestone.

```
proto/          common.proto, raft.proto, master.proto, chunk.proto
include/        common/, raft/, master/, chunk/, client/
src/            raft/, master/, chunk/, client/, benchmark/
config/         master*.json, chunk*.json, client.json
scripts/        single_node.sh, start_cluster.sh, stop_cluster.sh
CMakeLists.txt
README.md
```

## Modification policy

1. **Do not edit `layer1/base-storage/` in place** for SentinelFS features. Add extensions under `layer1/enhancements/` or wrap with new CMake targets at the repo root.
2. Document any unavoidable upstream patches in `layer1/enhancements/patches/` with a README explaining why.
3. Keep [ATTRIBUTION.md](../ATTRIBUTION.md) updated when rebasing onto a new upstream commit.

## SentinelFS-specific configs

Docker and Compose configs under `deploy/docker/config/` are **NEW**. They adapt upstream JSON configs to container service names and are not part of the vendored tree.
