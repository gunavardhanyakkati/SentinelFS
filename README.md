# SentinelFS — Enterprise File Synchronization & Intelligent Operations Platform

SentinelFS is an enterprise-grade, three-layer distributed file synchronization platform inspired by commercial storage fabrics (e.g. Nasuni):

1. **Layer 1 (Distributed Storage)**: C++ distributed file storage with Raft-replicated metadata namespace, chunk servers, active re-replication, and heartbeats.
2. **Layer 2 (Enterprise Synchronization)**: C++ sync daemon monitoring local directories via `inotify` featuring chunk-level deduplication, zstd compression, transparent version rollback history, and hot local LRU cache.
3. **Layer 3 (Intelligent Operations)**: Python Model Context Protocol (MCP) server exposing storage metrics and tools to natural-language LLM agents (Storage Health, Failure Diagnosis, and Capacity Planning).

---

## Project Status
All Milestones (0 through 7) are fully implemented, verified, and passing baseline benchmarks.

| Layer | Status | Key Features |
|-------|--------|--------------|
| **Layer 1 — Storage** | **Complete** | Raft consensus, chain replication, heartbeat monitoring, Prom metrics. |
| **Layer 2 — Sync** | **Complete** | inotify watch, delta sync, deduplication, zstd compression, LRU Cache. |
| **Layer 3 — Agents** | **Complete** | MCP JSON-RPC Server, Health/Diagnosis/Capacity planning agents, Ops CLI. |

---

## Documentation Index

- **Architecture Details**: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- **Operations & Run Guide**: [docs/OPERATIONS_GUIDE.md](docs/OPERATIONS_GUIDE.md)
- **Inherited vs New Code**: [docs/INHERITED_VS_NEW.md](docs/INHERITED_VS_NEW.md)
- **Performance Report**: [benchmarks/BENCHMARK_REPORT.md](benchmarks/BENCHMARK_REPORT.md)

---

## Repository Layout
```
SentinelFS/
├── layer1/
│   ├── base-storage/      # INHERITED — Upstream C++ distributed file system
│   └── enhancements/      # SentinelFS Layer 1 extensions (Raft replication / master upgrades)
├── layer2/                # Sync daemon, delta compiler, LRU Cache, zstd compression (C++)
├── layer3/                # MCP server, specialized AI agents, and Natural-Language CLI (Python)
├── deploy/
│   ├── docker/            # Docker Compose profiles (Single-node / replicated cluster)
│   ├── kubernetes/        # Production-grade K8s StatefulSet & Headless Service manifests
│   └── prometheus/        # Metrics scraping configuration
├── scripts/               # Automated validation & test suites
├── docs/                  # System architecture, operations guides, and design criteria
└── benchmarks/            # Automated performance benchmarks and compiled reports
```

---

## Milestones Roadmap

| # | Milestone | Status | Details |
|---|-----------|--------|---------|
| 0 | Foundation | **Complete** | Directory layouts, docker compose structures, base-storage vendor. |
| 1 | Enhanced storage | **Complete** | Heartbeats, active re-replication, prometheus metrics listeners. |
| 2 | Sync client + delta sync | **Complete** | inotify watcher, delta sync, network bandwidth trackers. |
| 3 | Dedup + versioning | **Complete** | SHA-256 deduplication, version snapshots, metadata rollback RPCs. |
| 4 | Cache + compression | **Complete** | Local persistent LRU cache, transparent zstd compression. |
| 5 | Kubernetes + observability | **Complete** | StatefulSets, headless services, Grafana dashboards. |
| 6 | MCP + agents | **Complete** | MCP JSON-RPC server, Health/Diagnosis/Capacity agents. |
| 7 | Benchmarks + docs | **Complete** | Automated benchmark suite, reports, operations guide. |

---

## Attribution & License
Layer 1 is built on the upstream C++ base storage system **[dhruv7539/distributed-file-storage](https://github.com/dhruv7539/distributed-file-storage)** vendored under `layer1/base-storage/`.
All SentinelFS-specific enhancements reside outside the base directory. PERMIT/MIT-Licensed.
