# SentinelFS

**A distributed file synchronization and storage system, built built from the ground up in C++.**

SentinelFS is a systems-programming project exploring how to keep metadata consistent across nodes, replicate and deduplicate file data, synchronize client changes efficiently, and keep operating through node and client failures.

> This is a learning and engineering project, not a production storage platform. The goal was to implement the underlying distributed-systems problems myself and understand their trade-offs — not to build something that competes with commercial systems.

---

## Architecture

Metadata and data are deliberately kept on separate paths:

```
Client daemon (inotify, chunking, dedup, cache)
        │
        ├── metadata ops ──► Master cluster (Raft-replicated)
        │                     namespace, chunk map, leases, versions
        │
        └── chunk data ───► Chunk Servers (chain-replicated)
                              heartbeats, re-replication

Layer 3 (Python, read-only): MCP server + agents surface cluster
state for operators — outside the consensus/replication path.
```

Small, frequent metadata mutations go through Raft. Large chunk payloads move directly between the client and chunk servers over a replication chain, so the consensus layer never carries file bytes.

## What's implemented

**Storage core**
- Raft consensus for metadata (leader election, log replication with conflict/truncation handling, majority commit, state persisted across restarts) — implemented directly, not via a Raft library.
- Chunk servers with heartbeat-based failure detection and active re-replication back to the target replication factor.
- Chain replication for chunk writes: client → primary → next replica → next, committed to Raft metadata only once the chain confirms.

**Sync engine**
- `inotify`-driven local watcher and delta sync: files are split into fixed-size chunks, hashed with SHA-256, and only changed/new chunks are transferred.
- Content-addressed deduplication with reference counting — when a chunk's ref count hits zero (last version referencing it is gone), it's retired and reclaimed from chunk servers.
- Transparent zstd compression and a disk-backed LRU cache for hot reads.

**Consistency and concurrency**
- Lease-based locking (Shared-Read / Exclusive-Write), replicated through Raft so lease state survives a leader failover. Leases carry a TTL and support recall when a conflicting client needs access.
- Version history: old chunk mappings stay addressable until reclaimed by the retention policy, so a file can be rolled back.
- Offline editing: local changes queue while disconnected and replay on reconnect; if both local and remote changed since the last sync point, the local copy is preserved as a conflict file rather than overwritten.

**Encryption**
- Per-chunk keys derived from content hash, AES-256-GCM encryption, tenant-scoped key wrapping — so the storage layer never needs plaintext, while identical chunks are still deduplicated by their (encrypted) content identity.
- The master checks tenant ownership before honoring a dedup write-bypass, closing the existence-probing gap that naive cross-tenant content-addressed dedup otherwise has.

**Operations**
- Prometheus metrics from master and chunk servers, Grafana dashboards.
- An MCP server exposing live cluster state (via the real CLI and metrics endpoint, not mocked data) to three narrow agents: storage health, failure diagnosis, capacity planning. This layer reads state; it has no influence over Raft, replication, or locking.

**Deployment**
- Docker Compose for single-node and multi-master cluster setups.
- Kubernetes manifests (StatefulSets, headless services, Prometheus/Grafana) for a clustered deployment — typically exercised locally as 3 masters / 3 chunk servers / replication factor 3, to test leader failover and node loss.

## Current scope and limitations

- **Fixed-size chunking, not content-defined.** An insertion near the start of a file shifts every later chunk boundary and defeats dedup for anything but pure appends. Content-defined (rolling-hash) chunking is the natural next step.
- **No FUSE/POSIX mount.** SentinelFS syncs a watched local directory; it doesn't present a lazily-hydrated virtual namespace the way a true global file system does.
- **Failure testing covers process kill/restart, not network chaos.** The integration scripts (`scripts/m*-test.sh`) start real master/chunk processes, kill them, and verify Raft re-election and lease/metadata persistence — a real correctness test, but not fault injection under packet loss or long partitions.
- **Reads are sequential, not fan-out parallel across replicas.**

## Repository layout

```
SentinelFS/
├── layer1/base-storage/    # Raft, master, chunk servers, leases, crypto
├── layer2/                 # Sync daemon, delta sync, dedup, cache, compression
├── layer3/                 # MCP server and operational agents
├── deploy/                 # Docker Compose, Kubernetes, Prometheus configs
├── scripts/                # Integration and failure tests
├── docs/                   # Architecture and design notes
└── benchmarks/             # Benchmark harness and measured results
```

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — design details
- [docs/REFERENCE_ARCHITECTURE.md](docs/REFERENCE_ARCHITECTURE.md) — reference architecture
- [docs/OPERATIONS_GUIDE.md](docs/OPERATIONS_GUIDE.md) — running it
- [benchmarks/BENCHMARK_REPORT.md](benchmarks/BENCHMARK_REPORT.md) — measured throughput, compression, and cache numbers on a local cluster

## Stack

C++17, gRPC, Raft, LevelDB · Linux inotify, SHA-256, Zstandard, OpenSSL · Python, MCP, Prometheus, Grafana · Docker, Kubernetes

## License

MIT
