#!/usr/bin/env bash
# Build Layer 2 sync daemon (Linux / WSL2)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT/layer2"

cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
echo "Built: layer2/build/sentinelfs_sync_daemon"
