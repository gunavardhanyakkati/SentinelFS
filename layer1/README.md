# Layer 1 — Distributed Storage

This directory contains **Layer 1** of SentinelFS: the distributed storage foundation.

## Layout

```
layer1/
├── base-storage/     # Inherited from dhruv7539/distributed-file-storage (see ATTRIBUTION.md)
└── enhancements/     # SentinelFS-specific Layer 1 changes (Milestone 1+)
```

## `base-storage/` (inherited — do not modify in place)

The `base-storage/` tree is a vendored copy of the upstream distributed file system:

- **Upstream**: https://github.com/dhruv7539/distributed-file-storage
- **Pinned commit**: `dd3ff2f816b5a4aa7a8d68f94c7e8b80614a6f68`

It provides:

- Raft-replicated metadata cluster (master servers)
- Chunk servers with chain replication
- Heartbeat-based failure detection
- gRPC client library and CLI

Build and run instructions for the base system live in `base-storage/README.md`.

## `enhancements/` (SentinelFS — Milestone 1+)

Future Layer 1 work (richer metadata, active re-replication, Prometheus metrics, configurable chunk size) lives in `enhancements/`. **Milestone 1 is complete** — see [enhancements/README.md](enhancements/README.md).

See [docs/INHERITED_VS_NEW.md](../docs/INHERITED_VS_NEW.md) for the full ownership map.
