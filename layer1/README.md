# Layer 1 — Distributed Storage

This directory contains **Layer 1** of SentinelFS: the distributed storage foundation.

## Layout

```
layer1/
├── base-storage/     # C++ distributed file system core
└── enhancements/     # SentinelFS-specific Layer 1 changes (Milestone 1+)
```

## `base-storage/`

The `base-storage/` tree contains the distributed file system core:

It provides:

- Raft-replicated metadata cluster (master servers)
- Chunk servers with chain replication
- Heartbeat-based failure detection
- gRPC client library and CLI

Build and run instructions for the base system live in `base-storage/README.md`.

## `enhancements/` (SentinelFS — Milestone 1+)

Future Layer 1 work (richer metadata, active re-replication, Prometheus metrics, configurable chunk size) lives in `enhancements/`. **Milestone 1 is complete** — see [enhancements/README.md](enhancements/README.md).
