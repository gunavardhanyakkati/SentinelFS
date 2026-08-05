# Architecture

SentinelFS is an enterprise file synchronization and intelligent operations platform organized in three distinct, integrated layers.

## Three-Layer Model

```
┌─────────────────────────────────────────────────────────────┐
│ Layer 3 – Intelligent Operations (Agentic AI)               │
│  MCP Server · Storage Health Agent · Failure Diagnosis      │
│  Capacity Planning Agent · Natural language ops interface   │
│  (Fully Implemented & Verified)                             │
└─────────────────────────────┬───────────────────────────────┘
                              │ MCP Tools
┌─────────────────────────────▼───────────────────────────────┐
│ Layer 2 – Enterprise Synchronization                        │
│  inotify daemon · Delta sync · Dedup · Versioning           │
│  Conflict resolution · LRU cache · Compression              │
│  (Fully Implemented & Verified)                             │
└─────────────────────────────┬───────────────────────────────┘
                              │ gRPC
┌─────────────────────────────▼───────────────────────────────┐
│ Layer 1 – Distributed Storage                               │
│  Raft metadata · Chunk servers · Chain replication          │
│  Heartbeats · Active re-replication · Prometheus Metrics    │
│  (Fully Implemented & Verified)                             │
└─────────────────────────────────────────────────────────────┘
```

---

## Layer 1 — Distributed Storage
The base storage engine consists of a high-performance C++ cluster.

| Component | Technology | Role |
|-----------|------------|------|
| **Master Node** | C++ / gRPC / Raft / LevelDB | Manages the namespace directory tree (backed by LevelDB), chunk location allocations, lease locking, and replicates metadata transactions via Raft. |
| **Chunk Servers** | C++ / gRPC / Chain Replication | Store raw fixed-size chunks (default 1MB) on disk and participate in pipeline write replication. |
| **Storage CLI (`dfs_cli`)** | C++ | Low-level C++ executable to fetch, put, verify, or restore files directly. |

---

## Layer 2 — Enterprise Synchronization
Layer 2 consists of a local sync daemon running as a C++ service that monitors folders for updates and performs efficient uploads.

### Key Mechanisms:
1. **Continuous Watcher**: Uses Linux `inotify` to track filesystem additions, moves, edits, and deletions in real-time.
2. **Delta Sync**: Hashes chunks of files and performs differentials, uploading only modified chunks to reduce network overhead.
3. **Chunk-Level Deduplication**: Before uploading a chunk, the system checks if its SHA-256 checksum exists on the master. If it exists, the chunk upload is bypassed, and the file's metadata index is updated to point to the existing chunk.
4. **Versioning & Rollback**: Every synced update increments the file's version and creates a metadata snapshot in the master's history. Previous snapshots can be rolled back via RPCs.
5. **Conflict Resolution**: Detects concurrent local and remote edits. In case of a conflict, the daemon preserves the local version by renaming it to `<filename>.conflict.<timestamp>.<ext>`, and downloads the latest remote state as the primary file.
6. **Local LRU Cache**: Implements a client-side chunk cache (default limit 3.5MB). Hot chunks are served locally without fetching from the chunk servers.
7. **Transparent Compression**: Chunks are compressed using ZStandard (`zstd`) prior to network transmission, reducing network bandwidth significantly.
8. **Distributed Lease Locking**: Integrates Shared Read (SR) and Exclusive Write (EW) leases with periodic client heartbeats and recalls to provide concurrency control.
9. **LevelDB Namespace Backend**: Replaces in-memory namespace structures on Masters with a persistent, disk-backed LevelDB database, performing directory listings via sorting prefix iterator scans.

---

## Layer 3 — Intelligent Operations
Layer 3 connects the storage systems directly to AI agents using the Model Context Protocol (MCP).

### Components:
- **MCP Server** ([mcp_server.py](file:///c:/Users/Gunavardhan/SentinelFS/layer3/mcp-server/mcp_server.py)): Runs a Python JSON-RPC engine over standard I/O exposing 12 core tools to LLM models.
- **Natural Language Ops CLI** ([sentinel_ops_cli.py](file:///c:/Users/Gunavardhan/SentinelFS/layer3/cli/sentinel_ops_cli.py)): Resolves operator queries like *"diagnose failures"* or *"is the storage healthy?"* and routes them to the correct agent.
- **Storage Health Agent** ([storage_health_agent.py](file:///c:/Users/Gunavardhan/SentinelFS/layer3/agents/storage_health_agent.py)): Scrapes replication health indices and analyzes client cache hit rates.
- **Failure Diagnosis Agent** ([failure_diagnosis_agent.py](file:///c:/Users/Gunavardhan/SentinelFS/layer3/agents/failure_diagnosis_agent.py)): Monitors heartbeats, detects offline chunk servers, and commands replica recovery tasks.
- **Capacity Planning Agent** ([capacity_planning_agent.py](file:///c:/Users/Gunavardhan/SentinelFS/layer3/agents/capacity_planning_agent.py)): Tracks cluster growth rates and projects disk exhaustion trends.

---

## Deployment & Observability

### Containerization & Orchestration
- **Docker Compose**: Pre-packaged configs for a single-node setup (1 master, 1 chunk) and a replicated cluster (3 masters, 3 chunks).
- **Kubernetes**: Production-ready StatefulSet manifests for master and chunk servers, with automated service discovery, headless storage routing, and persistent volume bindings.

### Monitoring Stack
- **Prometheus**: Master and chunk servers host `/metrics` HTTP pages exposing internal request rates, queue sizes, replica stats, and consensus states.
- **Grafana**: Pre-configured dashboards display live visual charts of cluster throughput and system latency.
