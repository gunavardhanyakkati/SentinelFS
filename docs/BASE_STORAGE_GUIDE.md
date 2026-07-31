# Understanding Layer 1 Base Storage

This guide summarizes the inherited codebase at `layer1/base-storage/` for Milestone 0.

**Upstream**: [dhruv7539/distributed-file-storage](https://github.com/dhruv7539/distributed-file-storage)  
**Pinned commit**: `dd3ff2f816b5a4aa7a8d68f94c7e8b80614a6f68`

## Components

### Raft cluster (`src/raft/`)

- **RaftNode** — leader election, log replication, commit index
- **RaftLog** — persistent log entries
- **StateMachine** — applies committed entries to metadata state
- **RaftService** — gRPC service for RequestVote and AppendEntries

Three master processes form a Raft group. One leader handles client metadata writes; followers replicate the log.

### Master server (`src/master/`)

- **MetadataManager** — file/directory namespace, 16-shard locking
- **ChunkManager** — chunk placement, replica assignment, heartbeat tracking
- **MasterService** — gRPC API: create, delete, list, allocate chunks
- **MasterServer** — wires Raft + services + networking

### Chunk server (`src/chunk/`)

- **ChunkStore** — local disk storage for chunk blobs
- **ChunkService** — gRPC ReadChunk / WriteChunk
- **ChunkServer** — registers with master, sends heartbeats

Writes use **chain replication**: client → primary → secondary → tertiary.

### Client (`src/client/`)

- **DFSClient** — library: metadata via master, data directly with chunks
- **dfs_cli** — CLI for mkdir, write, read, ls, put, get, etc.
- **dfs_benchmark** — throughput/latency measurement

## RPC protocols (`proto/`)

| File | Purpose |
|------|---------|
| `common.proto` | Shared types, status codes, chunk handles |
| `raft.proto` | Raft peer RPCs |
| `master.proto` | Namespace and chunk allocation |
| `chunk.proto` | Chunk read/write |

## Request flow

### Write a file

1. Client asks master to create file metadata (Raft-replicated)
2. Master allocates chunk handles and replica locations
3. Client writes bytes directly to chunk servers (chain replication)
4. Client commits length to master

### Read a file

1. Client asks master for file info and chunk locations
2. Client reads from any live replica (failed nodes excluded via heartbeats)

## Configuration

JSON configs in `layer1/base-storage/config/`:

| File | Role |
|------|------|
| `master.json` | Master-0: client port 50051, raft 50061 |
| `master1.json` | Master-1: ports 50052 / 50062 |
| `master2.json` | Master-2: ports 50053 / 50063 |
| `chunk0.json`–`chunk2.json` | Chunk servers 50100–50102 |
| `client.json` | CLI: master address, timeouts |

Key parameters:

- `replication_factor`: 3 (default)
- `chunk_size_bytes`: 67108864 (64 MB)
- `heartbeat_interval_ms`: 3000–5000

## Local scripts (native Linux/macOS)

```bash
cd layer1/base-storage
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j$(nproc)

./scripts/single_node.sh build    # 1 master + 1 chunk
./scripts/start_cluster.sh build    # 3 + 3 cluster
./scripts/stop_cluster.sh
```

## SentinelFS Docker wrapper

SentinelFS adds Docker-specific configs under `deploy/docker/config/` that replace `localhost` with Compose service names. See [deploy/docker/README.md](../deploy/docker/README.md).

## What SentinelFS will change (Milestone 1+)

Documented in [MILESTONES.md](./MILESTONES.md):

- Richer metadata (owner, permissions, version, checksum, dedup ref count)
- Active re-replication (not just exclusion on failure)
- Smaller configurable chunks (4–8 MB for delta sync)
- Prometheus metrics endpoints

These changes will live in `layer1/enhancements/`, not as silent edits to this tree.
