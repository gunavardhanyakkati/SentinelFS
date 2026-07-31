#!/usr/bin/env bash
# Build the Layer 1 Docker image
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
docker compose --profile build build layer1
echo "Image built: sentinelfs/layer1:latest"
