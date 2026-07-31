#!/usr/bin/env bash
# Run dfs_cli against the cluster profile (master-0 leader)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
docker compose run --rm --no-deps \
  --entrypoint /opt/sentinelfs/dfs_cli \
  cli --config /config/cluster/client.json "$@"
