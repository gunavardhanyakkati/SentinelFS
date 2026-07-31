#!/usr/bin/env bash
# SentinelFS Milestone 6 Automated Verification Script
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CLI="${ROOT}/layer1/build/base-storage/dfs_cli"
DAEMON="${ROOT}/layer2/build/sentinelfs_sync_daemon"
OPS_CLI="${ROOT}/layer3/cli/sentinel_ops_cli.py"
MCP_SERVER="${ROOT}/layer3/mcp-server/mcp_server.py"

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

echo "=== SentinelFS Milestone 6 Verification ==="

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

# Export ENV for Python agents/mcp
export DFS_CLI="$CLI"
export CLIENT_CFG="$CLIENT_CFG"
export METRICS_URL="http://127.0.0.1:9090/metrics"
export DAEMON_LOG="$DAEMON_LOG"
export STATE_FILE="${TEST_DIR}/sync_state.json"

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

# Generate some file history
echo "[test] Writing files to generate version history..."
echo "initial state A" > "${WATCH_DIR}/m6_file.txt"
sleep 2
echo "modified state B" > "${WATCH_DIR}/m6_file.txt"
sleep 2

# --- VERIFICATION 1: MCP JSON-RPC Interface ---
echo -e "\n--- VERIFICATION 1: MCP JSON-RPC Interface ---"
echo "[test] Querying tools list over MCP JSON-RPC stdin/stdout..."
resp_list=$(echo '{"jsonrpc": "2.0", "method": "tools/list", "id": 1}' | python3 "$MCP_SERVER")
echo "Response: $resp_list"

if echo "$resp_list" | grep -q "list_nodes"; then
    echo "[PASS] tools/list parsed and returned tool list successfully."
else
    echo "[FAIL] tools/list failed."
    exit 1
fi

echo "[test] Calling list_nodes tool over MCP JSON-RPC..."
resp_call=$(echo '{"jsonrpc": "2.0", "method": "tools/call", "params": {"name": "list_nodes", "arguments": {}}, "id": 2}' | python3 "$MCP_SERVER")
echo "Response: $resp_call"

if echo "$resp_call" | grep -q "master-0"; then
    echo "[PASS] tools/call list_nodes returned nodes successfully."
else
    echo "[FAIL] tools/call list_nodes failed."
    exit 1
fi


# --- VERIFICATION 2: Agent Health Inspections ---
echo -e "\n--- VERIFICATION 2: Agent Health Inspections ---"
echo "[test] Querying Health Agent via NL CLI..."
python3 "$OPS_CLI" "Is the cluster healthy?"


# --- VERIFICATION 3: Failure Diagnostics ---
echo -e "\n--- VERIFICATION 3: Failure Diagnostics ---"
echo "[test] Querying Failure Diagnosis Agent via NL CLI..."
python3 "$OPS_CLI" "diagnose node failures"


# --- VERIFICATION 4: Capacity Planning ---
echo -e "\n--- VERIFICATION 4: Capacity Planning ---"
echo "[test] Querying Capacity Planning Agent via NL CLI..."
python3 "$OPS_CLI" "how many days until storage runs out?"


# --- VERIFICATION 5: File Snapshots & Restore ---
echo -e "\n--- VERIFICATION 5: File Snapshots & Restore ---"
echo "[test] Querying Version History via NL CLI..."
python3 "$OPS_CLI" "show history of /m6_file.txt"

echo "[test] Triggering version rollback via NL CLI..."
python3 "$OPS_CLI" "restore /m6_file.txt to version 1"

echo "[test] Verifying rollback result..."
if ! "$CLI" --config "$CLIENT_CFG" get /m6_file.txt "${TEST_DIR}/m6_restored.txt"; then
    echo "[FAIL] get command crashed or failed. Printing logs..."
    echo "=== MASTER LOG ==="
    cat "$MASTER_LOG"
    echo "=== CHUNK LOG ==="
    cat "$CHUNK_LOG"
    echo "=== DAEMON LOG ==="
    cat "$DAEMON_LOG"
    exit 1
fi
res_content=$(cat "${TEST_DIR}/m6_restored.txt" | tr -d '\r')
echo "Restored file content: '$res_content'"

if [ "$res_content" == "initial state A" ]; then
    echo "[PASS] Rollback completed successfully via NL CLI."
else
    echo "[FAIL] Rollback content mismatch. Printing logs..."
    echo "=== MASTER LOG ==="
    cat "$MASTER_LOG"
    echo "=== CHUNK LOG ==="
    cat "$CHUNK_LOG"
    echo "=== DAEMON LOG ==="
    cat "$DAEMON_LOG"
    exit 1
fi

echo -e "\n======================================="
echo "=== ALL VERIFICATIONS PASSED ==="
echo "======================================="
