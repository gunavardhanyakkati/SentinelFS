#!/usr/bin/env bash
# Start full cluster (3 masters + 3 chunks) via Docker Compose
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
docker compose --profile cluster up --build "$@"
