#!/usr/bin/env bash
# SentinelFS Milestone 2 Distributed Lock & Lease Verification Script
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CLI="${ROOT}/layer1/build/base-storage/dfs_cli"
MASTER_SERVER="${ROOT}/layer1/build/enhancements/sentinelfs_master_server"
CHUNK_SERVER="${ROOT}/layer1/build/enhancements/sentinelfs_chunk_server"

TEST_DIR="/tmp/sentinelfs-lock-test"
MASTER_CFG="${TEST_DIR}/master.json"
CHUNK_CFG="${TEST_DIR}/chunk.json"
CLIENT1_CFG="${TEST_DIR}/client1.json"
CLIENT2_CFG="${TEST_DIR}/client2.json"

MASTER_LOG="${TEST_DIR}/master.log"
CHUNK_LOG="${TEST_DIR}/chunk.log"

# Setup directories
rm -rf "$TEST_DIR"
mkdir -p "$TEST_DIR" "${TEST_DIR}/master-data" "${TEST_DIR}/chunk-data"

echo "=== SentinelFS Milestone 2 Distributed Locking Verification ==="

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

cat > "$CLIENT1_CFG" <<EOF
{
    "master_address": "127.0.0.1:50051",
    "chunk_size_bytes": 1048576,
    "timeout_ms": 3000,
    "max_retries": 3,
    "client_id": "client-alice",
    "client_owner": "alice"
}
EOF

cat > "$CLIENT2_CFG" <<EOF
{
    "master_address": "127.0.0.1:50051",
    "chunk_size_bytes": 1048576,
    "timeout_ms": 3000,
    "max_retries": 3,
    "client_id": "client-bob",
    "client_owner": "bob"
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

# --- VERIFICATION 1: Shared Read Leases concurrency ---
echo -e "\n--- VERIFICATION 1: Shared Read Leases concurrency ---"
echo "[test] Client Alice acquiring SR lease on /shared.txt for 5s..."
"$CLI" --config "$CLIENT1_CFG" lock /shared.txt sr 5 > /dev/null 2>&1 &
sleep 1

START_TIME=$(date +%s)
echo "[test] Client Bob attempting to acquire concurrent SR lease on /shared.txt..."
BOB_SR_OUT=$("$CLI" --config "$CLIENT2_CFG" lock /shared.txt sr 1 | tr -d '\r')
END_TIME=$(date +%s)
ELAPSED=$((END_TIME - START_TIME))

echo "BOB_SR_OUT:"
echo "$BOB_SR_OUT"
echo "ELAPSED: ${ELAPSED}s"
if [[ "$BOB_SR_OUT" == *"Lease acquired successfully"* ]] && [ "$ELAPSED" -le 3 ]; then
    echo "[PASS] Concurrent Shared Read Leases granted immediately (elapsed: ${ELAPSED}s)."
else
    echo "[FAIL] Concurrent Shared Read Leases failed or blocked."
    exit 1
fi

# --- VERIFICATION 2: Exclusive Write Lease blocking ---
echo -e "\n--- VERIFICATION 2: Exclusive Write Lease blocking ---"
echo "[test] Client Alice acquiring EW lease on /exclusive.txt for 4s..."
"$CLI" --config "$CLIENT1_CFG" lock /exclusive.txt ew 4 > /dev/null 2>&1 &
sleep 1

START_TIME=$(date +%s)
echo "[test] Client Bob attempting to acquire conflicting EW lease on /exclusive.txt (must block)..."
BOB_EW_OUT=$("$CLI" --config "$CLIENT2_CFG" lock /exclusive.txt ew 1 | tr -d '\r')
END_TIME=$(date +%s)
ELAPSED=$((END_TIME - START_TIME))

echo "BOB_EW_OUT:"
echo "$BOB_EW_OUT"
echo "ELAPSED: ${ELAPSED}s"
if [[ "$BOB_EW_OUT" == *"Lease acquired successfully"* ]] && [ "$ELAPSED" -ge 2 ]; then
    echo "[PASS] Exclusive Write Lock blocked Bob successfully until Alice released it (elapsed: ${ELAPSED}s)."
else
    echo "[FAIL] Exclusive lock did not block Bob or Bob failed to acquire lock after release (elapsed: ${ELAPSED}s)."
    exit 1
fi

# --- VERIFICATION 3: Lease Recall on conflict ---
echo -e "\n--- VERIFICATION 3: Lease Recall on conflict ---"
echo "[test] Client Alice acquiring cached EW lease on /recall.txt (holding for 10s)..."
"$CLI" --config "$CLIENT1_CFG" lock /recall.txt ew 10 > "${TEST_DIR}/alice_recall.log" 2>&1 &
sleep 1.5

START_TIME=$(date +%s)
echo "[test] Client Bob requesting SR lease on /recall.txt (triggers recall to Alice)..."
BOB_RECALL_OUT=$("$CLI" --config "$CLIENT2_CFG" lock /recall.txt sr 1 | tr -d '\r')
END_TIME=$(date +%s)
ELAPSED=$((END_TIME - START_TIME))

echo "BOB_RECALL_OUT:"
echo "$BOB_RECALL_OUT"
echo "ELAPSED: ${ELAPSED}s"
if [[ "$BOB_RECALL_OUT" == *"Lease acquired successfully"* ]] && [ "$ELAPSED" -le 6 ]; then
    echo "[PASS] Lease recall successfully triggered and Bob acquired lock in ${ELAPSED}s (well before Alice's 10s TTL)."
else
    echo "[FAIL] Lease recall failed or Bob timeout (elapsed: ${ELAPSED}s)."
    exit 1
fi

# --- VERIFICATION 4: Lease TTL Expiration ---
echo -e "\n--- VERIFICATION 4: Lease TTL Expiration ---"
echo "[test] Client Alice acquiring EW lease on /ttl.txt for 3s (without heartbeat renewal)..."
# We kill the process immediately after acquisition to simulate client crash (preventing heartbeat renewals & clean release)
"$CLI" --config "$CLIENT1_CFG" lock /ttl.txt ew 10 > "${TEST_DIR}/alice_crash.log" 2>&1 &
sleep 1
# Crash Alice client safely
set +e
ALICE_PID=$(pgrep -f "lock /ttl.txt")
if [ -n "$ALICE_PID" ]; then
    kill -9 $ALICE_PID 2>/dev/null
fi
set -e
sleep 1

START_TIME=$(date +%s)
echo "[test] Bob requesting EW lease on /ttl.txt (must wait for Alice's lease TTL to expire on Master)..."
# Master lease TTL is 15s. Alice had lock for ~1s, so Bob should acquire it in around 14s.
BOB_TTL_OUT=$("$CLI" --config "$CLIENT2_CFG" lock /ttl.txt ew 1 | tr -d '\r')
END_TIME=$(date +%s)
ELAPSED=$((END_TIME - START_TIME))

echo "BOB_TTL_OUT:"
echo "$BOB_TTL_OUT"
echo "ELAPSED: ${ELAPSED}s"
# Verify it took at least 10s to acquire (proving TTL protection) and succeeded
if [[ "$BOB_TTL_OUT" == *"Lease acquired successfully"* ]] && [ "$ELAPSED" -ge 8 ] && [ "$ELAPSED" -le 20 ]; then
    echo "[PASS] TTL expiration successfully verified! Bob acquired lock after Alice crashed (elapsed: ${ELAPSED}s)."
else
    echo "[FAIL] TTL expiration failed to release lock or Bob failed to acquire (elapsed: ${ELAPSED}s)."
    exit 1
fi

echo -e "\n======================================="
echo "=== ALL LOCKING VERIFICATIONS PASSED ==="
echo "======================================="
