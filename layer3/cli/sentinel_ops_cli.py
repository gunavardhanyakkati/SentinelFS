#!/usr/bin/env python3
import sys
import os
import re

# Setup paths to import MCP tools directly
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "../.."))
sys.path.append(os.path.join(ROOT, "layer3/mcp-server"))
sys.path.append(os.path.join(ROOT, "layer3/agents"))

try:
    from mcp_server import TOOLS  # type: ignore
    import storage_health_agent  # type: ignore
    import failure_diagnosis_agent  # type: ignore
    import capacity_planning_agent  # type: ignore
except ImportError:
    from mcp_server import TOOLS  # type: ignore
    import storage_health_agent  # type: ignore
    import failure_diagnosis_agent  # type: ignore
    import capacity_planning_agent  # type: ignore

def print_help():
    print("\033[1;36m=== SentinelFS Intelligent Operations CLI ===\033[0m")
    print("Usage: python sentinel_ops_cli.py \"<natural language command>\"")
    print("\nSupported query types:")
    print("  - Health checks:    \"Is the storage healthy?\", \"check sync efficiency\"")
    print("  - Diagnostics:      \"Diagnose node failures\", \"are any chunk servers down?\"")
    print("  - Capacity plans:   \"How many days until storage runs out?\", \"plan storage capacity\"")
    print("  - File History:     \"Show history of /test.txt\", \"list versions of /version_test.txt\"")
    print("  - File Restore:     \"Restore /test.txt to version 2\", \"rollback /file.txt to v1\"")
    print("")

def run_nl_command(query):
    query_lower = query.lower()
    
    # 1. Version History Match
    history_match = re.search(r'(?:history|version|versions)\s+(?:of\s+)?(/[a-zA-Z0-9_\-\.]+)', query_lower)
    if history_match:
        file_path = history_match.group(1)
        print(f"\033[1mRouting to tool:\033[0m version_history for {file_path}...\n")
        res = TOOLS["version_history"]({"path": file_path})
        if isinstance(res, dict) and "history" in res:
            print(res["history"])
        else:
            print(res)
        return

    # 2. File Restore Match
    # matches e.g. "restore /file.txt to version 2" or "rollback /file.txt to v1"
    restore_match = re.search(r'(?:restore|rollback|revert)\s+(?:of\s+)?(/[a-zA-Z0-9_\-\.]+)\s+(?:to\s+)?(?:version|v)?\s*([0-9]+)', query_lower)
    if restore_match:
        file_path = restore_match.group(1)
        version = int(restore_match.group(2))
        print(f"\033[1mRouting to tool:\033[0m restore_file {file_path} to version {version}...\n")
        res = TOOLS["restore_file"]({"path": file_path, "version": version})
        if isinstance(res, dict) and "result" in res:
            print(res["result"])
        else:
            print(res)
        return

    # 3. Health Checks
    if any(k in query_lower for k in ["health", "healthy", "efficiency", "metrics", "performance"]):
        print("\033[1mRouting to Agent:\033[0m Storage Health Agent...\n")
        print(storage_health_agent.run_health_check())
        return

    # 4. Diagnostics & Failures
    if any(k in query_lower for k in ["fail", "diagnose", "diagnosis", "crashed", "down", "offline", "dead", "repair"]):
        print("\033[1mRouting to Agent:\033[0m Failure Diagnosis Agent...\n")
        print(failure_diagnosis_agent.diagnose_failures())
        return

    # 5. Capacity Planning
    if any(k in query_lower for k in ["capacity", "exhaustion", "days", "growth", "full", "limit", "project"]):
        print("\033[1mRouting to Agent:\033[0m Capacity Planning Agent...\n")
        print(capacity_planning_agent.plan_capacity())
        return

    # 6. Fallback Help
    print(f"\033[1;31mCould not classify query:\033[0m \"{query}\"\n")
    print_help()

def main():
    if len(sys.argv) < 2:
        print_help()
        sys.exit(1)
        
    query = sys.argv[1]
    run_nl_command(query)

if __name__ == "__main__":
    main()
