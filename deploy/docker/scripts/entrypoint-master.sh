#!/bin/bash
set -e

CONFIG="${1:-/config/single/master.json}"
mkdir -p /data

echo "[master] Starting with config: $CONFIG"
exec /opt/sentinelfs/sentinelfs_master_server "$CONFIG"
