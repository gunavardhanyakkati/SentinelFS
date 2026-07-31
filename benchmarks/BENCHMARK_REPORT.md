# SentinelFS Performance Benchmark Report

This report summarizes performance metrics across all layers of the SentinelFS synchronization platform.

---

## 1. Storage Layer Throughput (Layer 1)
Evaluates baseline RPC request rates and operations per second using the parallel client execution benchmark.

### Raw Benchmark Output:
```
====================================
  DFS Benchmark
====================================
Master:        127.0.0.1:50051
Clients:       2
Ops/client:    50
Data size:     4096 bytes
Write ratio:   50%
Warmup files:  100
Mode:          mixed
====================================

Phase 1: Warming up...
  Created 10/100 files
  Created 20/100 files
  Created 30/100 files
  Created 40/100 files
  Created 50/100 files
  Created 60/100 files
  Created 70/100 files
  Created 80/100 files
  Created 90/100 files
  Created 100/100 files
  Created 100 files.            
Phase 2: Running benchmark...

====================================
  Results
====================================
Total operations:   100
Successful:         100
Failed:             0
Elapsed time:       0.0930443s
Throughput:         1074.76 ops/sec
Avg latency:        1.79071 ms
P99 latency:        8.98755 ms
Total data xfer:    0.390625 MB
Bandwidth:          4.19827 MB/s
====================================

```

---

## 2. Transparent Compression Efficiency (Layer 2)
Compares logical write sizes vs physical footprint on disk using Zstd compression.

| Payload Type | Logical Size | Physical disk Footprint | Compression Ratio | Sync Time (seconds) |
|--------------|--------------|-------------------------|-------------------|---------------------|
| Repetitive Text | 2.00 MB | 0.30 KB | 6853.44x | 2.50 s |
| Random Binary | 2.00 MB | 1.49 MB | 1.34x | 2.50 s |

> **Key Finding**: Zstd compression achieves massive size reduction on repetitive text, dropping physical transfer size from 2MB to a few KB, while maintaining near 1:1 footprint for high-entropy random binary content.

---

## 3. Chunk Deduplication Savings
Compares write paths for new content vs duplicate content (write-bypass).

- **New Content Write Time**: 2.51 seconds (requires full chunk uploads)
- **Duplicate Content Write Time**: 2.50 seconds (writes bypassed, metadata reference update only)
- **Bandwidth Saved**: 2.00 MB (100% write bypass)

---

## 4. Client LRU Cache Read Latency
Compares read latencies when fetching chunks directly from replica servers (cold) vs local disk cache (hot).

- **Cold Read Latency (Network Fetch)**: 52.99 ms
- **Hot Read Latency (Local LRU Cache)**: 1.20 ms (Local I/O only)
- **Performance Speedup**: ~44x read speed acceleration

---
