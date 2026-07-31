#!/bin/bash
set -e

CONFIG="${1:-/config/single/chunk.json}"
mkdir -p /data

echo "[chunk] Starting with config: $CONFIG"
exec /opt/sentinelfs/sentinelfs_chunk_server "$CONFIG"
