# SentinelFS — Docker deployment for Layer 1

Docker Compose runs the inherited distributed storage layer without requiring native Linux build tools on the host.

## Profiles

| Profile | Services | Use case |
|---------|----------|----------|
| `single-node` | 1 master + 1 chunk | Development, quick smoke tests |
| `cluster` | 3 masters + 3 chunks | Multi-node Raft + replication demo |

## Quick start

From the **repository root**:

```bash
# Single-node cluster
docker compose --profile single-node up --build

# Full cluster (3 masters + 3 chunks)
docker compose --profile cluster up --build
```

## CLI usage

With the single-node profile running:

```bash
docker compose run --rm cli ls /
docker compose run --rm cli write /hello.txt "Hello, SentinelFS!"
docker compose run --rm cli read /hello.txt
docker compose run --rm cli info /hello.txt
```

With the cluster profile, use the same commands — the CLI container points at `master-0:50051`.

## Benchmark

```bash
docker compose run --rm cli dfs_benchmark --master master-0:50051 --clients 4 --ops 500 --mode metadata
```

## Configuration

Docker-specific JSON configs live in `deploy/docker/config/`:

- `single/` — single-node master, chunk, and client configs
- `cluster/` — three-master Raft group and three chunk servers

These adapt upstream configs to Docker Compose service names (`master-0`, `chunk-0`, etc.) instead of `localhost`.

## Build details

- **Dockerfile**: `deploy/docker/Dockerfile.layer1`
- **Build context**: repository root (copies `layer1/base-storage/`)
- **Base image**: Ubuntu 22.04 with gRPC, Protobuf, spdlog, nlohmann-json

## Ports (host mapping, single-node)

| Service | Port |
|---------|------|
| master-0 (client RPC) | 50051 |
| chunk-0 | 50100 |

Cluster profile additionally exposes masters on 50052–50053 and chunks on 50101–50102.

## Data persistence

Named volumes `sentinelfs-master-data` and `sentinelfs-chunk-data` persist metadata and chunk data across restarts for the single-node profile. Cluster profile uses per-service volumes.
