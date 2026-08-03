# Milestone 1 — Enhanced Storage Layer

## Deliverables

| Feature | Status | Location |
|---------|--------|----------|
| Rich metadata (owner, permissions, version, checksum) | Done | `proto/common.proto`, `metadata_manager` |
| Chunk metadata (checksum, dedup ref count, compression flag) | Done | `proto/common.proto`, `chunk_manager` |
| Active re-replication | Done | `enhancements/replication_manager.*` |
| Prometheus metrics | Done | `enhancements/metrics_*` |
| Configurable chunk size (8 MB default) | Done | `config.h`, Docker configs |
| Enhanced server binaries | Done | `sentinelfs_master_server`, `sentinelfs_chunk_server` |

## Build

```bash
cd layer1
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

Binaries:

- `build/enhancements/sentinelfs_master_server`
- `build/enhancements/sentinelfs_chunk_server`
- `build/base-storage/dfs_cli` (unchanged client)

## Docker (recommended)

```bash
docker compose --profile single-node up --build
```

Metrics endpoints:

| Service | URL |
|---------|-----|
| Master | http://localhost:9090/metrics |
| Chunk (single-node) | http://localhost:9091/metrics |

## Verify enriched metadata

```bash
docker compose run --rm --no-deps cli write /demo.txt "Hello, SentinelFS M1!"
docker compose run --rm --no-deps cli info /demo.txt
```

`GetFileInfo` now returns `owner`, `permissions`, `file_version`, `checksum`, and `chunk_size` (8388608).

## Verify re-replication (cluster profile)

```bash
docker compose --profile cluster up --build
# Write files, then kill a chunk container and watch master logs / metrics:
# sentinelfs_under_replicated_chunks, sentinelfs_replications_completed_total
```

## Prometheus metrics (master)

| Metric | Type | Description |
|--------|------|-------------|
| `sentinelfs_chunks_total` | gauge | Registered chunks |
| `sentinelfs_chunk_servers_live` | gauge | Live chunk servers |
| `sentinelfs_under_replicated_chunks` | gauge | Chunks below replication factor |
| `sentinelfs_replications_completed_total` | gauge | Successful re-replications |
| `sentinelfs_replications_failed_total` | gauge | Failed re-replication attempts |
| `sentinelfs_raft_is_leader` | gauge | 1 if this master is Raft leader |

## Prometheus metrics (chunk)

| Metric | Type | Description |
|--------|------|-------------|
| `sentinelfs_chunks_stored` | gauge | Chunks on this server |
| `sentinelfs_storage_bytes_available` | gauge | Free storage bytes |

See [patches/README.md](patches/README.md) for modifications to the base storage directory.
