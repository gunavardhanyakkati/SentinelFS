#!/usr/bin/env bash
# SentinelFS Milestone 4 Automated Verification Script
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CLI="${ROOT}/layer1/build/base-storage/dfs_cli"
DAEMON="${ROOT}/layer2/build/sentinelfs_sync_daemon"

TEST_DIR="/tmp/sentinelfs-test"
WATCH_DIR="${TEST_DIR}/watch"
CACHE_DIR="${TEST_DIR}/cache"
MASTER_CFG="${TEST_DIR}/master.json"
CHUNK_CFG="${TEST_DIR}/chunk.json"
CLIENT_CFG="${TEST_DIR}/client.json"
DAEMON_CFG="${TEST_DIR}/daemon.json"

MASTER_LOG="${TEST_DIR}/master.log"
CHUNK_LOG="${TEST_DIR}/chunk.log"
DAEMON_LOG="${TEST_DIR}/daemon.log"

# Setup directories
rm -rf "$TEST_DIR"
mkdir -p "$TEST_DIR" "$WATCH_DIR" "$CACHE_DIR" "${TEST_DIR}/master-data" "${TEST_DIR}/chunk-data"

echo "=== SentinelFS Milestone 4 Verification ==="

# 1. Write Config Files
cat > "$MASTER_CFG" <<EOF
{
    "id": "master-0",
    "address": "127.0.0.1:50051",
    "raft_address": "127.0.0.1:50061",
    "replication_factor": 1,
    "chunk_size_bytes": 1048576,
    "heartbeat_interval_ms": 1000,
    "metrics_port": 9090,
    "data_dir": "${TEST_DIR}/master-data",
    "peers": [],
    "version_retention_limit": 5
}
EOF

cat > "$CHUNK_CFG" <<EOF
{
    "id": "chunk-0",
    "address": "127.0.0.1:50052",
    "master_address": "127.0.0.1:50051",
    "data_dir": "${TEST_DIR}/chunk-data",
    "heartbeat_interval_ms": 1000
}
EOF

cat > "$CLIENT_CFG" <<EOF
{
    "master_address": "127.0.0.1:50051",
    "chunk_size_bytes": 1048576,
    "timeout_ms": 5000,
    "max_retries": 3,
    "retry_backoff_ms": 100
}
EOF

cat > "$DAEMON_CFG" <<EOF
{
    "watch_directory": "$WATCH_DIR",
    "remote_prefix": "/",
    "master_address": "127.0.0.1:50051",
    "chunk_size_bytes": 1048576,
    "queue_file": "${TEST_DIR}/sync_queue.json",
    "state_file": "${TEST_DIR}/sync_state.json",
    "cache_dir": "$CACHE_DIR",
    "cache_size_bytes": 3500000,
    "enable_compression": true,
    "sync_interval_ms": 1000,
    "timeout_ms": 5000
}
EOF

# 2. Start Services
echo "[test] Starting Master Server..."
"${ROOT}/layer1/build/enhancements/sentinelfs_master_server" "$MASTER_CFG" > "$MASTER_LOG" 2>&1 &
MASTER_PID=$!

echo "[test] Starting Chunk Server..."
"${ROOT}/layer1/build/enhancements/sentinelfs_chunk_server" "$CHUNK_CFG" > "$CHUNK_LOG" 2>&1 &
CHUNK_PID=$!

sleep 2

# Helper to stop background processes safely
cleanup() {
    echo "[test] Cleaning up background processes..."
    kill "$DAEMON_PID" 2>/dev/null || true
    kill "$CHUNK_PID" 2>/dev/null || true
    kill "$MASTER_PID" 2>/dev/null || true
    wait "$DAEMON_PID" "$CHUNK_PID" "$MASTER_PID" 2>/dev/null || true
}
trap cleanup EXIT

# 3. Start Sync Daemon
echo "[test] Starting Sync Daemon..."
"$DAEMON" "$DAEMON_CFG" > "$DAEMON_LOG" 2>&1 &
DAEMON_PID=$!
sleep 1

# --- VERIFICATION 1: Zstd Compression ---
echo -e "\n--- VERIFICATION 1: Zstd Compression ---"
echo "[test] Creating a 2.5MB highly compressible file..."
# Generate 2.5MB of repeating text pattern
python3 -c "print('SentinelFS Compression test ' * 100000)" > "${WATCH_DIR}/compress_test.txt"
sleep 2

# Verify file was uploaded
echo "[test] Checking file metadata via CLI..."
"$CLI" --config "$CLIENT_CFG" info /compress_test.txt

# Calculate total size of chunks stored in chunk server on disk
CHUNK_STORED_SIZE=$(du -sb "${TEST_DIR}/chunk-data" | cut -f1)
echo "[test] Physical chunk store directory size: $CHUNK_STORED_SIZE bytes (Uncompressed text was ~2.6 MB)"

if [ "$CHUNK_STORED_SIZE" -lt 50000 ]; then
    echo "[PASS] Compression successful! Physical storage size is less than 50KB."
else
    echo "[FAIL] Compression failed. Physical storage size ($CHUNK_STORED_SIZE) is too large."
    exit 1
fi

# Verify decompression by downloading
echo "[test] Verifying decompression via CLI get..."
"$CLI" --config "$CLIENT_CFG" get /compress_test.txt "${TEST_DIR}/downloaded.txt"
if cmp -s "${WATCH_DIR}/compress_test.txt" "${TEST_DIR}/downloaded.txt"; then
    echo "[PASS] Decompression verified! Recovered file matches original."
else
    echo "[FAIL] Decompressed file contents do not match."
    exit 1
fi


# --- VERIFICATION 2: LRU Caching & Hit-Rate Metrics ---
echo -e "\n--- VERIFICATION 2: LRU Caching & Hit-Rate Metrics ---"
# We stop the daemon to clear watch directory and simulate a download from remote cluster
echo "[test] Stopping sync daemon..."
kill "$DAEMON_PID"
wait "$DAEMON_PID" 2>/dev/null || true

echo "[test] Clearing local watch directory and state store..."
rm -f "${WATCH_DIR}/compress_test.txt"
rm -f "${TEST_DIR}/sync_state.json"

# Clean cache to ensure fresh starts
rm -rf "$CACHE_DIR"
mkdir -p "$CACHE_DIR"

echo "[test] Restarting sync daemon..."
"$DAEMON" "$DAEMON_CFG" > "$DAEMON_LOG" 2>&1 &
DAEMON_PID=$!
sleep 1

# Simulate a conflict edit to force the daemon to download /compress_test.txt (which triggers client read)
echo "[test] Writing local offline edits to trigger conflict..."
echo "offline local edit text" > "${WATCH_DIR}/compress_test.txt"
sleep 2

# The daemon should detect conflict, rename local edit to conflict, and download /compress_test.txt
# This download is the first read (Cache Misses for all 3 chunks).
# Let's check that cache folder now has chunk files
CACHE_COUNT=$(find "$CACHE_DIR" -type f | wc -l)
echo "[test] Cache folder contains $CACHE_COUNT files after first download (expected: 3)"

if [ "$CACHE_COUNT" -eq 3 ]; then
    echo "[PASS] Chunks cached successfully."
else
    echo "[FAIL] Cache directory does not contain 3 chunks."
    exit 1
fi

# Now we trigger the download a SECOND time
# Stop daemon, delete watch file, recreate conflict
echo "[test] Stopping sync daemon for second download test..."
kill "$DAEMON_PID"
wait "$DAEMON_PID" 2>/dev/null || true

rm -f "${WATCH_DIR}/compress_test.txt"
rm -f "${TEST_DIR}/sync_state.json"
echo "[test] Restarting sync daemon for second download test..."
"$DAEMON" "$DAEMON_CFG" > "$DAEMON_LOG" 2>&1 &
DAEMON_PID=$!
sleep 1

echo "[test] Triggering second conflict download..."
echo "offline local edit text second" > "${WATCH_DIR}/compress_test.txt"
sleep 2

echo "[test] Stopping sync daemon to print final metrics..."
kill "$DAEMON_PID"
wait "$DAEMON_PID" 2>/dev/null || true

# Check metrics output in Daemon Log
echo "[test] Daemon Log stats summary:"
grep -a "Sync daemon stopped" "$DAEMON_LOG"

if grep -a "Cache hits: 3" "$DAEMON_LOG" >/dev/null; then
    echo "[PASS] Cache hits hit 3/3 successfully (100% hit rate on second run)!"
else
    echo "[FAIL] Hit-rate metrics did not match expected cache hits."
    exit 1
fi


# --- VERIFICATION 3: LRU Eviction ---
echo -e "\n--- VERIFICATION 3: LRU Eviction ---"
# We start the daemon to upload a new 2MB file
echo "[test] Restarting daemon to upload evict_test.txt..."
"$DAEMON" "$DAEMON_CFG" > "$DAEMON_LOG" 2>&1 &
DAEMON_PID=$!
sleep 1

echo "[test] Creating a 2.0MB file..."
python3 -c "print('SentinelFS Eviction test ' * 80000)" > "${WATCH_DIR}/evict_test.txt"
sleep 2

# Stop daemon, delete state, write conflict to force conflict download of evict_test.txt
echo "[test] Stopping daemon to trigger eviction conflict..."
kill "$DAEMON_PID"
wait "$DAEMON_PID" 2>/dev/null || true

rm -f "${TEST_DIR}/sync_state.json"

echo "[test] Restarting daemon to trigger eviction download..."
"$DAEMON" "$DAEMON_CFG" > "$DAEMON_LOG" 2>&1 &
DAEMON_PID=$!
sleep 1

echo "[test] Triggering conflict on evict_test.txt..."
echo "offline local edit text for eviction test" > "${WATCH_DIR}/evict_test.txt"
sleep 2

echo "[test] Stopping daemon for final cache inspect..."
kill "$DAEMON_PID"
wait "$DAEMON_PID" 2>/dev/null || true

# Since cache limit is 3.5MB, and we added 2.0MB (2 chunks) to the existing 3.0MB (3 chunks)
# Total size was 5MB, which should trigger eviction of the oldest 2 chunks!
FINAL_CACHE_COUNT=$(find "$CACHE_DIR" -type f | wc -l)
echo "[test] Final Cache files count: $FINAL_CACHE_COUNT (expected: 3)"

# Let's check size of files in Cache Directory
CACHE_DIR_SIZE=$(du -sb "$CACHE_DIR" | cut -f1)
echo "[test] Cache directory size on disk: $CACHE_DIR_SIZE bytes"

if [ "$CACHE_DIR_SIZE" -le 3500000 ] && [ "$FINAL_CACHE_COUNT" -eq 3 ]; then
    echo "[PASS] LRU Cache eviction successful! Cache size is under the 3.5MB limit."
else
    echo "[FAIL] LRU Cache eviction failed. Cache size exceeds limit or counts incorrect."
    exit 1
fi

echo -e "\n======================================="
echo "=== ALL VERIFICATIONS PASSED ==="
echo "======================================="
