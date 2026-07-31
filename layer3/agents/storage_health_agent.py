#!/usr/bin/env python3
import os
import sys

# Setup paths to import MCP tools directly
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "../.."))
sys.path.append(os.path.join(ROOT, "layer3/mcp-server"))

try:
    from mcp_server import TOOLS  # type: ignore
except ImportError:
    # Fallback to local import if run differently
    from mcp_server import TOOLS  # type: ignore

def run_health_check():
    report = []
    report.append("\033[1;36m=== SentinelFS Storage Health Report ===\033[0m")
    
    # 1. Check replication status
    repl_data = TOOLS["replication_status"]({})
    under_replicated = repl_data.get("under_replicated_chunks", 0)
    in_progress = repl_data.get("replications_in_progress", 0)
    
    report.append(f"\033[1mReplication Status:\033[0m {repl_data.get('status', 'unknown').upper()}")
    report.append(f"  Under-replicated chunks: {under_replicated}")
    report.append(f"  Replications in progress: {in_progress}")
    
    if under_replicated > 0:
        report.append("  \033[1;33m[WARNING] Storage replication is degraded. Some chunk servers may have crashed.\033[0m")
    else:
        report.append("  \033[1;32m[PASS] All chunks are fully replicated to matching policies.\033[0m")
        
    # 2. Check sync and cache hit rates
    sync_data = TOOLS["sync_status"]({})
    hits = sync_data.get("cache_hits", 0)
    misses = sync_data.get("cache_misses", 0)
    rate = sync_data.get("cache_hit_rate_pct", 0.0)
    
    report.append(f"\033[1mClient Cache Efficiency:\033[0m")
    report.append(f"  Cache Hits: {hits}")
    report.append(f"  Cache Misses: {misses}")
    report.append(f"  Hit Rate: {rate:.2f}%")
    
    if hits + misses > 0:
        if rate < 50.0:
            report.append("  \033[1;34m[INFO] Low cache hit rate detected. Storage reads are filling the cold cache.\033[0m")
        else:
            report.append("  \033[1;32m[PASS] Cache utilization is highly efficient (hot chunks active).\033[0m")
    else:
        report.append("  \033[1;34m[INFO] No cache accesses recorded yet.\033[0m")
        
    # 3. Overall Recommendation
    report.append("\033[1mRecommendations:\033[0m")
    if under_replicated > 0:
        report.append("  - Trigger chunk replication repairs using the failure diagnosis agent.")
    if hits + misses > 0 and rate < 50.0:
        report.append("  - Warm the cache by reading hot files before initiating intensive operations.")
    if under_replicated == 0 and (hits + misses == 0 or rate >= 50.0):
        report.append("  - Cluster is operating within nominal parameters. No actions required.")
        
    return "\n".join(report)

if __name__ == "__main__":
    print(run_health_check())
