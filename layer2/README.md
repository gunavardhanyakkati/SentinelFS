# Layer 2 — Enterprise Synchronization

**Status**: Milestone 2 complete

Layer 2 adds a Linux sync client on top of Layer 1 storage via gRPC.

## Components

| Directory | Purpose |
|-----------|---------|
| `sync/` | Delta sync engine, offline queue, bandwidth tracker, chunk hashing |
| `daemon/` | inotify-based sync daemon (`sentinelfs_sync_daemon`) |
| `config/` | Example daemon configuration |

## Features (Milestone 2)

- **inotify watcher** — watches a local directory for create / modify / delete
- **Delta sync** — SHA-256 per chunk; only changed chunks are uploaded
- **Offline queue** — JSON-backed queue when master is unreachable; replay on reconnect
- **Bandwidth measurement** — logs full vs delta sync bytes and chunk counts

## Build (Linux / WSL2)

Requires Layer 1 build dependencies (gRPC, Protobuf, spdlog, nlohmann-json, OpenSSL):

```bash
./scripts/build-sync-daemon.sh
# Binary: layer2/build/sentinelfs_sync_daemon
```

Or manually:

```bash
cd layer2
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

> **Note:** The sync daemon uses Linux `inotify` and is not built for native Windows. Use WSL2 or a Linux VM. Layer 1 can still run in Docker on Windows.

## Run

1. Start Layer 1 cluster (Docker or native):

```bash
docker compose --profile single-node up
```

2. Create watch directory and config:

```bash
mkdir -p /tmp/sentinelfs-watch /tmp/sentinelfs
# Edit layer2/config/sync_daemon.json — set watch_directory and master_address
```

3. Start daemon:

```bash
./layer2/build/sentinelfs_sync_daemon layer2/config/sync_daemon.json
```

4. Create or edit files under the watch directory — they sync to the remote namespace automatically.

## Demo script

```bash
./scripts/m2-demo.sh
```

## Delta sync behavior

1. **First sync** — all chunks uploaded (full sync)
2. **Subsequent edits** — only chunks whose SHA-256 changed are uploaded
3. **Offline** — events queued to `queue_file`; drained when master responds
4. **Logs** — `[bandwidth] delta sync: X/Y chunks uploaded...`

## Interface to Layer 1

Uses existing master/chunk gRPC APIs from `layer1/base-storage/`:

- `CreateFile`, `AllocateChunk`, `WriteChunk`, `ReportCompletedWrite`
- `DeleteFile`, `GetFileInfo`, `ListDirectory`, `Mkdir`

Chunk size must match Layer 1 config (`8388608` bytes by default after M1).
