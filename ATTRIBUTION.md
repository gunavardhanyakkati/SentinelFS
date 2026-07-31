# Attribution

SentinelFS builds on open-source work. This file records upstream sources and license obligations.

## Layer 1 Base Storage

**Project**: [dhruv7539/distributed-file-storage](https://github.com/dhruv7539/distributed-file-storage)

**Description**: GFS-inspired distributed file system in C++ with Raft consensus, gRPC, and chunk-based storage.

**Location in SentinelFS**: `layer1/base-storage/`

**Pinned commit**: `dd3ff2f816b5a4aa7a8d68f94c7e8b80614a6f68`

**License**: MIT (see upstream repository)

**What we inherited**:

- Raft metadata cluster (`include/raft/`, `src/raft/`)
- Master server and metadata management (`include/master/`, `src/master/`)
- Chunk servers and chain replication (`include/chunk/`, `src/chunk/`)
- gRPC protocol definitions (`proto/`)
- Client library and CLI (`include/client/`, `src/client/`)
- Benchmark tool (`src/benchmark/`)
- Build system (`CMakeLists.txt`) and cluster scripts (`scripts/`)

**What SentinelFS adds** (not from upstream):

- Three-layer architecture (storage + sync + agentic operations)
- Layer 2 enterprise synchronization (inotify daemon, delta sync, dedup, versioning)
- Layer 3 MCP server and operational agents
- Docker Compose and Kubernetes deployment manifests
- Prometheus metrics and observability
- Enhanced metadata, active re-replication, and other Layer 1 improvements in `layer1/enhancements/`

## How to update the vendored base

To pull a newer upstream version:

```bash
cd layer1/base-storage
git remote add upstream https://github.com/dhruv7539/distributed-file-storage.git  # first time only
git fetch upstream
git checkout <commit-or-tag>
```

Then update the pinned commit hash in this file and in `docs/INHERITED_VS_NEW.md`.

## SentinelFS

All code outside `layer1/base-storage/` is original SentinelFS work unless otherwise noted in this file.
