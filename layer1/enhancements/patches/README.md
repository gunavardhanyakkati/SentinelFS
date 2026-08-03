# Milestone 1 — Base Storage Patches

SentinelFS Milestone 1 required extending the C++ distributed storage system.
Per project policy, unavoidable base storage changes are documented here.   

## Modified files in `layer1/base-storage/`

| File | Change |
|------|--------|
| `proto/common.proto` | Extended `FileMetadata` and `ChunkInfo` with owner, permissions, version, checksum, dedup ref count, compression flag |
| `proto/master.proto` | `CreateFileRequest` owner/permissions; `ReportCompletedWriteRequest` chunk checksum |
| `include/common/config.h` | Default chunk size 8 MB; `metrics_port` on master/chunk configs |
| `src/common/config.cpp` | Load `metrics_port` from JSON |
| `include/master/metadata_manager.h` | Enriched `FileEntry`; `create_file(owner, permissions)`; `bump_file_version()` |
| `src/master/metadata_manager.cpp` | Serialize/deserialize new fields |
| `include/master/chunk_manager.h` | Extended `ChunkMetadata`; under-replication detection API |
| `src/master/chunk_manager.cpp` | Re-replication helpers, checksum storage, metrics counts |
| `include/master/master_server.h` | `MasterStateMachine` takes configurable chunk size |
| `src/master/master_server.cpp` | Rich metadata in Raft apply; version bump on write |
| `src/master/master_service.cpp` | Populate enriched metadata in RPC responses |

## New code in `layer1/enhancements/`

| Component | Purpose |
|-----------|---------|
| `ReplicationManager` | Active re-replication via ReadChunk + ReplicateChunk gRPC |
| `MetricsRegistry` + `MetricsHttpServer` | Prometheus text exposition at `GET /metrics` |
| `sentinelfs_master_server` | Enhanced master binary (replication + metrics) |
| `sentinelfs_chunk_server` | Enhanced chunk binary (metrics) |

## Rebase guidance

When updating the vendored base, re-apply these patches or merge equivalent functionality into `layer1/enhancements/` wrappers.
