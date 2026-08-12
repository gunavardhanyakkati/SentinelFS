# Layer 3 — Intelligent Operations (Agentic AI + MCP)

**Status**: **Complete** (Milestone 6)

This layer connects the SentinelFS storage and sync cluster to AI agents using the **Model Context Protocol (MCP)**, providing automated storage operations, health checks, and capacity planning.

## Components

| Directory | Purpose |
|---|---|
| [mcp-server/](mcp-server/) | Standalone JSON-RPC Model Context Protocol server exposing cluster management interfaces. |
| [agents/](agents/) | Specialized Python AI agents (Storage Health, Failure Diagnosis, and Capacity Planning). |
| [cli/](cli/) | Natural-language query CLI router routing operator inputs to tools and agents. |

## Exposed MCP Tools

SentinelFS implements a standard JSON-RPC stdin/stdout interface exposing 12 tools for agent execution:

- **Cluster Topology**: `list_nodes` (list master/chunk nodes), `node_health` (ping check on node address).
- **File System Namespace**: `find_file` (resolve path metadata), `list_chunks` (retrieve chunk location allocations).
- **Operations & Repairs**: `repair_replica` (trigger recovery of under-replicated chunks), `rebalance_cluster` (distribute chunk loads).
- **Sync & Versions**: `sync_status` (cache rates / transfer logs), `version_history` (list file snapshots), `restore_file` (rollback file version).
- **Diagnostics & Metrics**: `storage_usage` (total usage rates), `replication_status` (replica health states), `get_metrics` (expose master HTTP Prometheus page).
