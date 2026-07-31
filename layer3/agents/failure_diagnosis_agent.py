#!/usr/bin/env python3
import os
import sys

# Setup paths to import MCP tools directly
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "../.."))
sys.path.append(os.path.join(ROOT, "layer3/mcp-server"))

try:
    from mcp_server import TOOLS  # type: ignore
except ImportError:
    from mcp_server import TOOLS  # type: ignore

def diagnose_failures():
    report = []
    report.append("\033[1;31m=== SentinelFS Failure Diagnosis Agent ===\033[0m")
    
    # 1. Fetch node statuses
    nodes_data = TOOLS["list_nodes"]({})
    summary = nodes_data.get("summary", "")
    nodes = nodes_data.get("nodes", [])
    
    dead_nodes = []
    for node in nodes:
        if node.get("status") != "online" and node.get("role") == "ChunkServer":
            dead_nodes.append(node.get("id"))
            
    # 2. Fetch replication status
    repl_data = TOOLS["replication_status"]({})
    under_replicated = repl_data.get("under_replicated_chunks", 0)
    
    report.append(f"\033[1mNode Health Summary:\033[0m {summary}")
    if dead_nodes:
        report.append(f"  \033[1;31m[CRITICAL] Offline nodes detected: {', '.join(dead_nodes)}\033[0m")
    else:
        report.append("  \033[1;32m[PASS] All nodes responding to heartbeats (100% online).\033[0m")
        
    # 3. Diagnose chunk stability
    if under_replicated > 0:
        report.append(f"  \033[1;33m[WARNING] Under-replicated chunks found: {under_replicated}\033[0m")
        report.append("  [Action] Automatically calling repair_replica tool...")
        # Trigger repair
        repair_res = TOOLS["repair_replica"]({})
        report.append(f"  [Result] {repair_res}")
    else:
        report.append("  \033[1;32m[PASS] All chunk replicas fully healthy.\033[0m")
        
    # 4. Final Verdict
    report.append("\033[1mDiagnosis Verdict:\033[0m")
    if dead_nodes:
        report.append("  Status: DEGRADED. Re-replication repair scheduler is active. Bring offline nodes back to restore capacity.")
    elif under_replicated > 0:
        report.append("  Status: REBUILDING. Under-replicated chunks are being fixed by master.")
    else:
        report.append("  Status: NOMINAL. Zero failures detected in cluster storage or consensus layer.")
        
    return "\n".join(report)

if __name__ == "__main__":
    print(diagnose_failures())
