#!/usr/bin/env bash
# Milestone 2 demo: delta sync + bandwidth measurement
# Prerequisites: Layer 1 cluster running, sync daemon built
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
WATCH="${WATCH_DIR:-/tmp/sentinelfs-watch}"
MASTER="${MASTER_ADDR:-localhost:50051}"
CONFIG="${ROOT}/layer2/config/sync_daemon.json"
DAEMON="${ROOT}/layer2/build/sentinelfs_sync_daemon"

mkdir -p "$WATCH" /tmp/sentinelfs
mkdir -p "$(dirname "$CONFIG")"

# Write runtime config
cat > "$CONFIG" <<EOF
{
    "watch_directory": "$WATCH",
    "remote_prefix": "/",
    "master_address": "$MASTER",
    "chunk_size_bytes": 8388608,
    "queue_file": "/tmp/sentinelfs/sync_queue.json",
    "state_file": "/tmp/sentinelfs/sync_state.json",
    "sync_interval_ms": 2000,
    "timeout_ms": 10000,
    "max_retries": 5
}
EOF

if [[ ! -x "$DAEMON" ]]; then
    echo "Building sync daemon..."
    "$ROOT/scripts/build-sync-daemon.sh"
fi

echo "=== Milestone 2 demo ==="
echo "Watch directory: $WATCH"
echo "Master: $MASTER"
echo ""
echo "Start the daemon in another terminal:"
echo "  $DAEMON $CONFIG"
echo ""
echo "Then run:"
echo "  echo 'full sync test' > $WATCH/hello.txt     # first upload (all chunks)"
echo "  echo 'append more data' >> $WATCH/hello.txt  # delta sync (changed chunks only)"
echo ""
echo "Check bandwidth stats in daemon logs: [bandwidth] delta sync: ..."
