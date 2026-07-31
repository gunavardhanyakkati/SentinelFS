# Operations & Run Guide

This guide describes how to build, run, test, and monitor the SentinelFS platform.

---

## 1. Prerequisites
Ensure you have the following packages installed in your Ubuntu/WSL environment:
```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake libgrpc++-dev protobuf-compiler-grpc \
                       libprotobuf-dev libzstd-dev libspdlog-dev libgoogle-glog-dev \
                       libgtest-dev python3 python3-venv
```

---

## 2. Compiling the Codebase

### Build Layer 1 & Layer 2 (C++)
Run the following compile commands inside WSL:
```bash
cd /mnt/c/Users/Gunavardhan/SentinelFS/layer1
cmake -B build
cmake --build build -j$(nproc)
```
This builds all distributed storage binaries (`dfs_cli`, `master_server`, `chunk_server`, `dfs_benchmark`) and the continuous sync daemon (`sentinelfs_sync_daemon`).

---

## 3. Running the Storage Cluster

### Option A: Local Scripts (Fast Testing)
Start a single master and chunk server cluster locally:
```bash
cd /mnt/c/Users/Gunavardhan/SentinelFS/layer1/base-storage
./scripts/single_node.sh
```

### Option B: Docker Compose
Run the cluster inside Docker containers:
```bash
cd /mnt/c/Users/Gunavardhan/SentinelFS/deploy/docker
docker-compose --profile cluster up --build -d
```

### Option C: Kubernetes StatefulSets
Deploy a replicated cluster to a Kubernetes namespace (e.g. Minikube):
```bash
kubectl apply -f /mnt/c/Users/Gunavardhan/SentinelFS/deploy/kubernetes/master-statefulset.yaml
kubectl apply -f /mnt/c/Users/Gunavardhan/SentinelFS/deploy/kubernetes/chunk-statefulset.yaml
```

---

## 4. Launching the Sync Daemon
To watch a local directory for changes and automatically replicate updates to the remote namespace, write a configuration JSON file (e.g., `daemon.json`) and run the daemon:

```json
{
    "watch_directory": "/tmp/my-watch-folder",
    "remote_prefix": "/",
    "master_address": "127.0.0.1:50051",
    "chunk_size_bytes": 1048576,
    "queue_file": "/tmp/sync_queue.json",
    "state_file": "/tmp/sync_state.json",
    "cache_dir": "/tmp/my-cache-folder",
    "cache_size_bytes": 3670016,
    "enable_compression": true,
    "sync_interval_ms": 500,
    "timeout_ms": 5000
}
```

Start the daemon:
```bash
./layer2/build/sentinelfs_sync_daemon daemon.json
```

---

## 5. Intelligent Operations CLI (Layer 3)
Run queries in natural language using the Operations CLI:

```bash
cd /mnt/c/Users/Gunavardhan/SentinelFS/layer3/cli
```

### Examples:
- **Inspect Cluster Health**:
  ```bash
  python3 sentinel_ops_cli.py "is the storage cluster healthy"
  ```
- **Diagnose Faults**:
  ```bash
  python3 sentinel_ops_cli.py "diagnose failures"
  ```
- **Exhaustion Forecast**:
  ```bash
  python3 sentinel_ops_cli.py "when will the disk space run out"
  ```
- **Restore a File**:
  ```bash
  python3 sentinel_ops_cli.py "rollback /document.txt to version 1"
  ```

---

## 6. Running Performance Benchmarks
To run the automated benchmark runner and generate a performance report:
```bash
python3 /mnt/c/Users/Gunavardhan/SentinelFS/benchmarks/sentinel_benchmark.py
```
This output is written to: [benchmarks/BENCHMARK_REPORT.md](file:///c:/Users/Gunavardhan/SentinelFS/benchmarks/BENCHMARK_REPORT.md).

---

## 7. Metrics & Observability
Scrape raw Prometheus metrics from the master endpoint:
```bash
curl http://127.0.0.1:9090/metrics
```
Exposed metrics include:
- `raft_term` / `raft_is_leader` (Consensus state)
- `sentinelfs_active_chunk_servers` (Node health)
- `sentinelfs_under_replicated_chunks` (Replication status)
- `sentinelfs_total_uploaded_bytes` (Bandwidth consumption)
- `sentinelfs_cache_hits` / `sentinelfs_cache_misses` (Cache hit efficiency)
