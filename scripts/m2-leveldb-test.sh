#!/usr/bin/env bash
# SentinelFS Milestone 2 LevelDB Metadata Store Verification Script
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CLI="${ROOT}/layer1/build/base-storage/dfs_cli"
MASTER_SERVER="${ROOT}/layer1/build/enhancements/sentinelfs_master_server"
CHUNK_SERVER="${ROOT}/layer1/build/enhancements/sentinelfs_chunk_server"

TEST_DIR="/tmp/sentinelfs-leveldb-test"
MASTER_CFG="${TEST_DIR}/master.json"
CHUNK_CFG="${TEST_DIR}/chunk.json"
CLIENT_CFG="${TEST_DIR}/client.json"

MASTER_LOG="${TEST_DIR}/master.log"
CHUNK_LOG="${TEST_DIR}/chunk.log"

# Setup directories
rm -rf "$TEST_DIR"
mkdir -p "$TEST_DIR" "${TEST_DIR}/master-data" "${TEST_DIR}/chunk-data"

echo "=== SentinelFS Milestone 2 LevelDB Metadata Store Verification ==="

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
    "timeout_ms": 3000,
    "max_retries": 3,
    "client_id": "client-leveldb-test",
    "client_owner": "system"
}
EOF

# 2. Start Services
echo "[test] Starting Master Server..."
"$MASTER_SERVER" "$MASTER_CFG" > "$MASTER_LOG" 2>&1 &
MASTER_PID=$!

echo "[test] Starting Chunk Server..."
"$CHUNK_SERVER" "$CHUNK_CFG" > "$CHUNK_LOG" 2>&1 &
CHUNK_PID=$!

sleep 2

# Helper to stop background processes safely
cleanup() {
    echo "[test] Cleaning up background processes..."
    kill "$CHUNK_PID" 2>/dev/null || true
    kill "$MASTER_PID" 2>/dev/null || true
    wait "$CHUNK_PID" "$MASTER_PID" 2>/dev/null || true
}
trap cleanup EXIT

# --- VERIFICATION 1: Create Files & Directories ---
echo -e "\n--- VERIFICATION 1: Create Files & Directories ---"
echo "[test] Creating dirs /dir1, /dir1/subdir1, /dir2..."
"$CLI" --config "$CLIENT_CFG" mkdir /dir1
"$CLI" --config "$CLIENT_CFG" mkdir /dir1/subdir1
"$CLI" --config "$CLIENT_CFG" mkdir /dir2

echo "[test] Creating and writing files..."
"$CLI" --config "$CLIENT_CFG" write /file1.txt "LevelDB is fast"
"$CLI" --config "$CLIENT_CFG" write /dir1/file2.txt "LSM persistence"
"$CLI" --config "$CLIENT_CFG" write /dir1/subdir1/file3.txt "Nested paths prefix scan"

# Check contents
F1_OUT=$("$CLI" --config "$CLIENT_CFG" read /file1.txt | tr -d '\r')
F2_OUT=$("$CLI" --config "$CLIENT_CFG" read /dir1/file2.txt | tr -d '\r')
F3_OUT=$("$CLI" --config "$CLIENT_CFG" read /dir1/subdir1/file3.txt | tr -d '\r')

if [ "$F1_OUT" = "LevelDB is fast" ] && [ "$F2_OUT" = "LSM persistence" ] && [ "$F3_OUT" = "Nested paths prefix scan" ]; then
    echo "[PASS] All files written and read back successfully."
else
    echo "[FAIL] File content mismatch. F1: '$F1_OUT', F2: '$F2_OUT', F3: '$F3_OUT'"
    exit 1
fi

# --- VERIFICATION 2: Directory listing prefix scans ---
echo -e "\n--- VERIFICATION 2: Directory listing prefix scans ---"
echo "[test] Running directory list on /dir1..."
LS_OUT=$("$CLI" --config "$CLIENT_CFG" ls /dir1 | tr -d '\r')
echo "$LS_OUT"

# Verify list contains direct children (file2.txt, subdir1) but NOT sub-children (file3.txt)
if [[ "$LS_OUT" == *"/dir1/file2.txt"* ]] && [[ "$LS_OUT" == *"/dir1/subdir1"* ]] && [[ "$LS_OUT" != *"/dir1/subdir1/file3.txt"* ]]; then
    echo "[PASS] Directory listing prefix iterator scan works correctly with direct child filtering."
else
    echo "[FAIL] Directory listing returned incorrect entries."
    exit 1
fi

# --- VERIFICATION 3: LSM On-Disk Persistence across reboots ---
echo -e "\n--- VERIFICATION 3: LSM On-Disk Persistence across reboots ---"
echo "[test] Shutting down Master and Chunk servers..."
kill "$CHUNK_PID" 2>/dev/null || true
kill "$MASTER_PID" 2>/dev/null || true
wait "$CHUNK_PID" "$MASTER_PID" 2>/dev/null || true

echo "[test] Verifying LevelDB files exist on disk..."
if [ -d "${TEST_DIR}/master-data/metadata.db" ]; then
    echo "[PASS] LevelDB directory metadata.db exists."
else
    echo "[FAIL] LevelDB database metadata.db not found on disk."
    exit 1
fi

echo "[test] Restarting Master and Chunk servers..."
"$MASTER_SERVER" "$MASTER_CFG" >> "$MASTER_LOG" 2>&1 &
MASTER_PID=$!
"$CHUNK_SERVER" "$CHUNK_CFG" >> "$CHUNK_LOG" 2>&1 &
CHUNK_PID=$!

sleep 2

echo "[test] Reading files after reboot..."
F1_REBOOT_OUT=$("$CLI" --config "$CLIENT_CFG" read /file1.txt | tr -d '\r')
F2_REBOOT_OUT=$("$CLI" --config "$CLIENT_CFG" read /dir1/file2.txt | tr -d '\r')
F3_REBOOT_OUT=$("$CLI" --config "$CLIENT_CFG" read /dir1/subdir1/file3.txt | tr -d '\r')

if [ "$F1_REBOOT_OUT" = "LevelDB is fast" ] && [ "$F2_REBOOT_OUT" = "LSM persistence" ] && [ "$F3_REBOOT_OUT" = "Nested paths prefix scan" ]; then
    echo "[PASS] All metadata successfully persisted in LevelDB across server reboots!"
else
    echo "[FAIL] Reboot persistence check failed. F1: '$F1_REBOOT_OUT', F2: '$F2_REBOOT_OUT', F3: '$F3_REBOOT_OUT'"
    exit 1
fi

echo -e "\n======================================="
echo "=== ALL LEVELDB VERIFICATIONS PASSED ==="
echo "======================================="
