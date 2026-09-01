# SentinelFS Live Demo Guide

This guide provides a structured, 5-minute live demo script to present SentinelFS during an interview or technical presentation.

---

## Preparation (Before starting the demo)
1. Ensure your WSL Ubuntu environment has the code compiled.
2. Clear any old temporary test directories:
   ```bash
   rm -rf /tmp/sentinelfs-test
   ```

---

## Step 1: Boot the cluster & Sync Daemon
Explain that SentinelFS consists of a metadata cluster (replicated via Raft) and chunk storage nodes.

1. **Launch the servers and sync daemon** in one command using our Milestone 6 verification script (which keeps them running in the background):
   ```bash
   # In WSL
   cd /mnt/c/Users/Gunavardhan/SentinelFS
   ./scripts/m6-test.sh
   ```
   *Note: This script will run the automated check suite. Once it finishes, the background servers (`master-0` and `chunk-0`) and the `sentinelfs_sync_daemon` will be active, and `/tmp/sentinelfs-test/watch/` will be mounted.*

---

## Step 2: Continuous Sync & Conflict Handling (Layer 2)
Show that editing files locally propagates updates automatically.

1. **Create and write a local file** in the watched directory:
   ```bash
   echo "Initial state A" > /tmp/sentinelfs-test/watch/demo.txt
   ```
2. **Verify it was uploaded** using the storage CLI:
   ```bash
   ./layer1/build/base-storage/dfs_cli --config /tmp/sentinelfs-test/client.json ls /
   ```
   *Show that `demo.txt` is listed.*
3. **Simulate a concurrent write conflict** (offline local edit vs remote write):
   - Modify the local file offline (stop the daemon or simulate a write):
     ```bash
     echo "bob's local change" > /tmp/sentinelfs-test/watch/demo.txt
     ```
   - Inject a concurrent write directly to the master server:
     ```bash
     ./layer1/build/base-storage/dfs_cli --config /tmp/sentinelfs-test/client.json write /demo.txt "alice's remote change"
     ```
   - Show that the sync daemon automatically renamed Bob's local change to `demo.conflict.<timestamp>.txt` and downloaded Alice's remote update as the primary file:
     ```bash
     ls -la /tmp/sentinelfs-test/watch/
     ```

---

## Step 3: Transparent Compression & Deduplication
Show how SentinelFS optimizes storage capacity.

1. **Create a highly repetitive text file** (e.g. 2.0MB):
   ```bash
   python3 -c "print('SentinelFS ' * 200000)" > /tmp/sentinelfs-test/watch/compressible.txt
   ```
2. **Check the physical size** in the chunk server folder vs logical file size:
   ```bash
   # Logical size
   ls -lh /tmp/sentinelfs-test/watch/compressible.txt # -> ~2.2 MB
   
   # Physical stored size after Zstd compression
   ls -lh /tmp/sentinelfs-test/chunk-data/chunks/
   ```
   *Point out that the chunk files are only a few hundred bytes (a **6,800× compression ratio**)!*

3. **Verify Deduplication (Write-Bypass)**:
   - Create a duplicate copy of the same file:
     ```bash
     cp /tmp/sentinelfs-test/watch/compressible.txt /tmp/sentinelfs-test/watch/duplicate.txt
     ```
   - Show that the write synced instantly because the chunk checksum already existed in the cluster.
   - Point out that the physical storage directory size did not increase at all, proving 100% deduplication.

---

## Step 4: Versioning & Natural-Language Rollback (Layer 3)
Expose the agentic AI capabilities of the platform.

1. **Check version history** of `demo.txt` using the Operations CLI query router:
   ```bash
   python3 layer3/cli/sentinel_ops_cli.py "show version history for /demo.txt"
   ```
   *Show the printed list of versions (v1, v2, etc.) and timestamps.*

2. **Roll back to an older state** using natural language:
   ```bash
   python3 layer3/cli/sentinel_ops_cli.py "rollback /demo.txt to version 1"
   ```
3. **Verify the rollback**:
   ```bash
   cat /tmp/sentinelfs-test/watch/demo.txt
   ```
   *Show that the file content has returned to its original state.*

---

## Step 5: Intelligent Operations & Failure Diagnostics (AI Agents)
Show how operators can monitor cluster parameters in real-time.

1. **Query Storage Health**:
   ```bash
   python3 layer3/cli/sentinel_ops_cli.py "is the storage cluster healthy"
   ```
   *Show the formatted report detailing consensus state and LRU cache hit rate.*

2. **Run Failure Diagnosis**:
   ```bash
   python3 layer3/cli/sentinel_ops_cli.py "diagnose failures in the cluster"
   ```
   *Show the output confirming zero failures and active heartbeat status.*

3. **Forecast Disk Space Growth**:
   ```bash
   python3 layer3/cli/sentinel_ops_cli.py "when will the disk space run out"
   ```
   *Show the growth projection calculating growth velocities.*

---

## Clean up
Stop all background processes when done:
```bash
pkill -f sentinelfs_chunk_server
pkill -f sentinelfs_master_server
pkill -f sentinelfs_sync_daemon
```
