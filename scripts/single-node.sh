#!/usr/bin/env bash
# Start single-node cluster (1 master + 1 chunk) via Docker Compose
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
docker compose --profile single-node up --build "$@"
