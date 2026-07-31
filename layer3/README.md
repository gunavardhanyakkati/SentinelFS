# Layer 3 — Intelligent Operations (Agentic AI + MCP)

**Status**: Planned (Milestone 6)

This layer exposes SentinelFS cluster and sync state through an **MCP server** and Python agents for operational intelligence.

## Planned components

| Directory       | Purpose                                              |
|-----------------|------------------------------------------------------|
| `mcp-server/`   | Model Context Protocol server exposing cluster tools |
| `agents/`       | Storage Health, Failure Diagnosis, Capacity Planning |
| `cli/`          | Natural-language operations interface              |

## Planned MCP tools

- `list_nodes`, `node_health`, `list_chunks`, `find_file`
- `storage_usage`, `replication_status`, `repair_replica`, `rebalance_cluster`
- `sync_status`, `version_history`, `restore_file`, `get_metrics`

See the project specification in [docs/ARCHITECTURE.md](../docs/ARCHITECTURE.md).
