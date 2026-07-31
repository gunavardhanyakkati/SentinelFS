#!/usr/bin/env bash
# Run dfs_cli inside Docker (requires cluster running on sentinelfs network)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
docker compose run --rm --no-deps cli "$@"
