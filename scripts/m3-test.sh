#!/usr/bin/env bash
# SentinelFS Milestone 3 Automated Verification Script
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CLI="${ROOT}/layer1/build/base-storage/dfs_cli"
DAEMON="${ROOT}/layer2/build/sentinelfs_sync_daemon"

TEST_DIR="/tmp/sentinelfs-test"
WATCH_DIR="${TEST_DIR}/watch"
MASTER_CFG="${TEST_DIR}/master.json"
CHUNK_CFG="${TEST_DIR}/chunk.json"
CLIENT_CFG="${TEST_DIR}/client.json"
DAEMON_CFG="${TEST_DIR}/daemon.json"

MASTER_LOG="${TEST_DIR}/master.log"
CHUNK_LOG="${TEST_DIR}/chunk.log"
DAEMON_LOG="${TEST_DIR}/daemon.log"

# Setup directories
rm -rf "$TEST_DIR"
mkdir -p "$TEST_DIR" "$WATCH_DIR" "${TEST_DIR}/master-data" "${TEST_DIR}/chunk-data"

echo "=== SentinelFS Milestone 3 Verification ==="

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
    "address": "127.0.0.1:50100",
    "master_address": "127.0.0.1:50051",
    "data_dir": "${TEST_DIR}/chunk-data",
    "max_storage_bytes": 1073741824,
    "heartbeat_interval_ms": 1000,
    "metrics_port": 9091
}
EOF

cat > "$CLIENT_CFG" <<EOF
{
    "master_address": "127.0.0.1:50051",
    "chunk_size_bytes": 1048576,
    "timeout_ms": 5000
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
    "sync_interval_ms": 500,
    "timeout_ms": 5000,
    "max_retries": 3
}
EOF

# 2. Start Servers
echo "[test] Starting Master Server..."
"${ROOT}/layer1/build/enhancements/sentinelfs_master_server" "$MASTER_CFG" > "$MASTER_LOG" 2>&1 &
MASTER_PID=$!
sleep 2

echo "[test] Starting Chunk Server..."
"${ROOT}/layer1/build/enhancements/sentinelfs_chunk_server" "$CHUNK_CFG" > "$CHUNK_LOG" 2>&1 &
CHUNK_PID=$!
sleep 2

# Helper function to stop processes on exit
cleanup() {
    echo "[test] Cleaning up background processes..."
    kill $DAEMON_PID || true
    kill $CHUNK_PID || true
    kill $MASTER_PID || true
    echo "[test] Copying logs and state to host workspace for inspection..."
    mkdir -p "${ROOT}/test-output"
    cp -r "$TEST_DIR"/* "${ROOT}/test-output/" || true
}
trap cleanup EXIT

# 3. Start Sync Daemon
echo "[test] Starting Sync Daemon..."
"$DAEMON" "$DAEMON_CFG" > "$DAEMON_LOG" 2>&1 &
DAEMON_PID=$!
sleep 2

# ──────────────────────────────────────────────────────────────
# VERIFICATION 1: Deduplication
# ──────────────────────────────────────────────────────────────
echo -e "\n--- VERIFICATION 1: Deduplication ---"
echo "[test] Creating a unique 2.5MB file..."
dd if=/dev/urandom of="${WATCH_DIR}/dedup1.bin" bs=1024 count=2500
sleep 3

echo "[test] Copying file contents to dedup2.bin (100% duplicate)..."
cp "${WATCH_DIR}/dedup1.bin" "${WATCH_DIR}/dedup2.bin"
sleep 4

# Check daemon logs for bypass/dedup activity
if grep -q "bypassing write" "$DAEMON_LOG"; then
    echo "[PASS] Deduplication detected! Writes bypassed successfully."
else
    echo "[FAIL] Deduplication not logged. Check daemon logs:"
    cat "$DAEMON_LOG"
    exit 1
fi

# ──────────────────────────────────────────────────────────────
# VERIFICATION 2: Versioning & Rollback
# ──────────────────────────────────────────────────────────────
echo -e "\n--- VERIFICATION 2: Versioning & Rollback ---"
echo "[test] Writing version_test.txt with 'state A'..."
echo "state A" > "${WATCH_DIR}/version_test.txt"
sleep 2

echo "[test] Modifying version_test.txt to 'state B'..."
echo "state B" > "${WATCH_DIR}/version_test.txt"
sleep 2

echo "[test] Modifying version_test.txt to 'state C'..."
echo "state C" > "${WATCH_DIR}/version_test.txt"
sleep 2

echo "[test] Querying version history via CLI..."
"$CLI" --config "$CLIENT_CFG" history /version_test.txt

echo "[test] Restoring version 1 (state A)..."
"$CLI" --config "$CLIENT_CFG" restore /version_test.txt 1
sleep 1

echo "[test] Verifying contents of restored version..."
RESTORED_VAL=$("$CLI" --config "$CLIENT_CFG" read /version_test.txt)
echo "Restored value: '$RESTORED_VAL'"
if [ "$RESTORED_VAL" = "state A" ]; then
    echo "[PASS] Version rollback successful! Restored state A matches."
else
    echo "[FAIL] Restored value does not match. Got: '$RESTORED_VAL', Expected: 'state A'"
    exit 1
fi

# ──────────────────────────────────────────────────────────────
# VERIFICATION 3: Conflict Detection & Resolution
# ──────────────────────────────────────────────────────────────
echo -e "\n--- VERIFICATION 3: Conflict Detection & Resolution ---"
echo "[test] Writing initial conflict_test.txt..."
echo "base state" > "${WATCH_DIR}/conflict_test.txt"
sleep 2

echo "[test] Stopping sync daemon to simulate offline edits..."
kill $DAEMON_PID
sleep 1

echo "[test] Simulating local offline edits..."
echo "local edit text" > "${WATCH_DIR}/conflict_test.txt"

echo "[test] Simulating concurrent remote write..."
"$CLI" --config "$CLIENT_CFG" write /conflict_test.txt "remote concurrent text"
sleep 1

# Verify remote version is higher
"$CLI" --config "$CLIENT_CFG" info /conflict_test.txt

echo "[test] Restarting sync daemon..."
"$DAEMON" "$DAEMON_CFG" >> "$DAEMON_LOG" 2>&1 &
DAEMON_PID=$!
sleep 2

echo "[test] Touching conflict_test.txt to trigger modified watch event..."
touch "${WATCH_DIR}/conflict_test.txt"
sleep 4

echo "[test] Checking file system state..."
ls -la "$WATCH_DIR"

# Expecting original file to contain remote text and a renamed local conflict file to exist
if grep -q "remote concurrent text" "${WATCH_DIR}/conflict_test.txt"; then
    echo "[PASS] Original file updated to the latest remote state."
else
    echo "[FAIL] Original file does not match remote state."
    exit 1
fi

CONFLICT_FILE=$(find "$WATCH_DIR" -name "conflict_test.conflict.*.txt")
if [ -n "$CONFLICT_FILE" ]; then
    echo "[PASS] Conflict file created successfully at: $CONFLICT_FILE"
    CONFLICT_CONTENT=$(cat "$CONFLICT_FILE")
    echo "Conflict file content: '$CONFLICT_CONTENT'"
    if [ "$CONFLICT_CONTENT" = "local edit text" ]; then
        echo "[PASS] Conflict file content matches the offline local changes."
    else
        echo "[FAIL] Conflict file content incorrect. Got: '$CONFLICT_CONTENT'"
        exit 1
    fi
else
    echo "[FAIL] Renamed conflict file not found."
    exit 1
fi

echo -e "\n======================================="
echo "=== ALL VERIFICATIONS PASSED === "
echo "======================================="
