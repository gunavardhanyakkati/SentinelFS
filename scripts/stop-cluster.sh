#!/usr/bin/env bash
# Stop all SentinelFS Docker Compose services
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
docker compose --profile single-node --profile cluster down
