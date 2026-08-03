# REFERENCE ARCHITECTURE
## SentinelFS: A Linux-Native Global File Synchronization & Intelligent Operations Platform

An open-source distributed file synchronization platform: a Linux-native folder synchronization daemon with local caching, delta sync, and chunk-level deduplication, backed by a C++ Master/Chunk storage cluster with Raft consensus and chain replication. Designed to run as a lightweight client service and scale into a containerized multi-node cluster.

`C++17` · `gRPC` · `Raft` · `ZStandard` · `Model Context Protocol` · `Prometheus & Grafana` · `Docker & Kubernetes`

---

## 01 The idea in one paragraph

SentinelFS's core model is "decoupled metadata and data planes": your file metadata (namespace, directories, and chunk pointers) is replicated via Raft consensus across master nodes, while raw file content is chunked, compressed, and stored across a cluster of chunk servers. A local synchronization daemon runs as a C++ service on the client machines, using Linux `inotify` to track modifications in real-time, performing delta synchronization so that only changed blocks are sent over the network. Content-addressable hashes of these chunks allow the master to perform immediate deduplication and write-bypass, while client-side LRU caching and transparent ZStandard compression minimize latency and network overhead. The entire cluster state is exposed via the Model Context Protocol (MCP) to specialized AI agents, enabling autonomous failure diagnosis and capacity planning.

```
┌─────────────────────────────────────────────────────────────┐
│ Layer 3 – Intelligent Operations (Agentic AI)               │
│  MCP Server · Storage Health Agent · Failure Diagnosis      │
│  Capacity Planning Agent · Natural language ops interface   │
└─────────────────────────────┬───────────────────────────────┘
                              │ MCP JSON-RPC over stdio
┌─────────────────────────────▼───────────────────────────────┐
│ Layer 2 – Enterprise Synchronization                        │
│  inotify daemon · Delta sync · Dedup · Versioning           │
│  Conflict resolution · LRU cache · Compression              │
└─────────────────────────────┬───────────────────────────────┘
                              │ gRPC
┌─────────────────────────────▼───────────────────────────────┐
│ Layer 1 – Distributed Storage                               │
│  Raft metadata · Chunk servers · Chain replication          │
│  Heartbeats · Active re-replication · Prometheus Metrics    │
└─────────────────────────────────────────────────────────────┘
```

---

## 02 The three layers, and who does what

Every read and write operation crosses the layer boundaries. Keeping their responsibilities separate is the key to SentinelFS's performance, consistency, and scalability.

| Layer | Component | Software / Stack | Responsibility |
|---|---|---|---|
| **Layer 3: AI Operations** | Intelligent Agents | Python / MCP Server / CLI | Translates natural language operator queries, monitors cluster health, detects node failures, schedules chunk repairs, and projects storage exhaustion trends. |
| **Layer 2: Access & Sync** | Client Daemon | C++17 / inotify / Zstd / OpenSSL | Watcher daemon detects filesystem changes; delta engine handles deduplication, chunk compression, local LRU cache, version snapshotting, and conflict file copies. |
| **Layer 1: Storage** | Metadata & Chunks | C++17 / gRPC / Raft / LevelDB | The master node maintains the namespace tree and chunk locations, replicating edits via Raft. Chunk servers host raw data blocks and perform pipeline replication. |

### Why split data from metadata?
Large files are heavy and expensive to replicate under strict consensus protocols. By splitting metadata from data:
1. **Consensus is lightweight**: Only small transactional records (e.g., "File X points to Chunk A, B, C") are passed through the Raft log, maintaining high speed.
2. **Data transfer is direct**: Heavy raw bytes flow directly from the client to the chunk servers in parallel streams, bypassing the master nodes entirely and eliminating metadata server bandwidth bottlenecks.

---

## 03 Layer 1 — Distributed Storage Core

Layer 1 consists of a high-performance C++ cluster. It implements a replicated metadata system and a pipelined block storage architecture.

### How Layer 1 organizes storage:
- **Master Consensus via Raft**: Metadata changes (such as creating directories, renaming files, or appending chunks) are handled by a group of Master Nodes. These nodes run a **Raft consensus algorithm**. All mutations are written to a replicated write-ahead log and committed only after a quorum of masters acknowledges them.
- **Pipeline Chain Replication**: Chunk servers store chunks of data (default size 1MB or 8MB) as raw files on disk. When writing a new chunk:
  1. The client requests chunk allocation from the Master.
  2. The Master designates a replication chain (e.g., `ChunkServer-A` (Primary) $\rightarrow$ `ChunkServer-B` (Secondary) $\rightarrow$ `ChunkServer-C` (Tertiary)).
  3. The client sends write data directly to the Primary.
  4. The first server writes to its local disk and forwards the request down the chain to the Secondary, which writes and forwards to the Tertiary.
  5. Acknowledgments propagate back up the pipeline to the client, ensuring data is written to all replicas.
  6. **Metadata Commit**: The client reports the successful write to the Master using the `ReportCompletedWrite` RPC. The Master submits this change to the Raft consensus log, committing the chunk mapping to the active file metadata index only after a Raft quorum consensus is reached. This transaction ensures that chunks are only visible in the namespace once they are successfully stored.
- **Heartbeats & Active Re-Replication**: Chunk servers send periodic heartbeats (e.g., every 2 seconds) containing their status and stored chunk IDs to the Master. If a chunk server goes offline:
  1. The Master detects the heartbeat timeout.
  2. It scans its catalog to identify chunks whose active replica count falls below the target replication factor.
  3. The Master commands surviving chunk servers containing replicas of those chunks to replicate them to healthy servers (`ReplicateChunk` RPC), restoring cluster integrity automatically.

---

## 04 Layer 2 — The Synchronization Client & Sync Daemon

Layer 2 coordinates real-time synchronization, bandwidth reduction, and read caching on client workstations.

```
App writes a file
  │
  ▼
inotify watcher detects write
  │
  ▼
Delta Sync Engine chunks file (e.g., 1MB)
  │
  ▼
Compute SHA-256 hash for each chunk
  │
  ▼
For each changed chunk:
  │
  ├──► Check Master for chunk hash (Deduplication)
  │      │
  │      ├───► Hash exists? ──► Map metadata index (100% Write-Bypass)
  │      │
  │      └───► New hash?
  │             │
  │             ▼
  │           Compress chunk using Zstd
  │             │
  │             ▼
  │           Write via Chain Replication to Chunk Servers
  │             │
  │             ▼
  │           Store decompressed chunk in local Client LRU Cache
  │
  ▼
Report completed write & update local sync_state.json
```

### Core Sync Mechanisms:
- **inotify Watcher (`inotify_watcher.cpp`)**: Registers directory descriptors with the Linux kernel's inotify interface. It captures creation, modification, moving, and deletion events, batching close events to prevent redundant sync runs.
- **Offline Change Queue (`change_queue.cpp`)**: Stores pending synchronization work (conceptually tracking operation types, target file paths, timestamps, and pending sync states) rather than full copies of every mutated file. The exact JSON schema is an implementation detail not defined by the high-level architecture. Once connection health checks pass, the daemon replays and drains the queue to sync changes.
- **Delta Sync Engine (`delta_sync_engine.cpp`)**: Compares current chunk hashes of modified files against the client's local database (`sync_state.json`). It isolates and transfers only the chunks that contain edits, drastically saving WAN bandwidth.
- **Content-Addressable Deduplication**: Prior to uploading a chunk, the client passes its SHA-256 hash to the master node in the `AllocateChunkRequest`. If the master finds a matching chunk hash in its system index, it updates the file mapping (while retaining previous chunk mappings in the master database), and returns `already_exists = true`. The client skips the upload entirely, yielding **100% network write-bypass**.
- **Transparent Compression**: Chunks are compressed using ZStandard (`zstd`) prior to gRPC transfer. The client transparently decompresses retrieved chunks on read operations.
- **Local LRU Cache (`lru_cache.cpp`)**: Disk-backed, size-bounded local chunk cache (default 3.5MB in testing). Hot read chunks are served instantly from local storage, eliminating gRPC network roundtrips.

---

## 05 Consistency, Version History, and Conflict Copies

### Global Namespace & Versioning
Since all sync clients speak to the same Master Raft group, there is a single authoritative directory tree. 
- Every file update increments the file's logical version on the Master.
- The Master retains the historical chunk mapping array for each version.
- Users can query old versions via `dfs_cli history` and roll back a file to a specified version using `dfs_cli restore <path> <version>`, which conceptually shifts the active metadata mapping back to that version's chunk list and properties.

#### Concrete Versioning & Restore Walkthrough:
1. **Initial Upload**: File `report.docx` is synchronized at **Version 1**, pointing to data chunks `[A, B, C]`.
2. **Client Mutation**: Alice modifies the file. The sync daemon calculates chunk differences, uploading only the changed chunk `D`. The Master commits **Version 2**, updating the active chunk index list to `[A, D, C]`.
3. **Viewing History**: Bob runs `dfs_cli history report.docx`. The Master returns metadata summaries for both **Version 1** and **Version 2**.
4. **Triggering Rollback**: Bob decides the edits are incorrect and runs `dfs_cli restore report.docx 1`.
5. **Rollback Resolution**: The Master shifts the active file mapping for `report.docx` back to Version 1's chunk list (`[A, B, C]`). When Bob or other clients read the file, they retrieve chunks `A`, `B`, and `C` again.

### Version Retention & Garbage Collection
Because the Master retains historical chunk mappings for previous file versions, orphaned chunks would cause storage to grow indefinitely. To prevent this, SentinelFS uses a reference-counted garbage collection (GC) mechanism:
- **Version Retention Limit**: The Master maintains a configurable limit of historical snapshots per file (default limit is `10` versions). When a new file version is committed, the oldest snapshot exceeding this retention limit is evicted from the `entry.history` queue on the Master.
- **Chunk Dereferencing**: Upon snapshot eviction, the Master recalculates the set of unique chunks referenced by the active file version and all remaining historical versions. Chunks that are no longer referenced anywhere are marked as **dereferenced**.
- **Reference Counting & Retirement**: The Master decrements the global deduplication reference count (`dedup_ref_count`) for each dereferenced chunk. When a chunk's reference count reaches `0`, the Master erases the checksum-to-chunk-ID mapping and registers the chunk in a `retired_chunks` set.
- **Physical Reclamation via Heartbeats**: ChunkServers periodically send `Heartbeat` RPCs reporting their hosted chunks. The Master checks the reported chunk list against the `retired_chunks` set and instructs the ChunkServers to delete retired chunks in the heartbeat response. The ChunkServers then physically purge the chunk files from local disk.

### Concurrency Model & Reader-Writer Isolation Caveat
The system does not enforce strict transactional isolation levels (such as Snapshot Isolation or MVCC) for concurrent operations:
- **Write Atomicity**: A client's write updates are only mapped on the Master when `ReportCompletedWrite` is called after all chunks are uploaded. Thus, a complete update appears atomic to subsequent lookups.
- **Reader-Writer Concurrency (Bob and Alice)**: If Bob queries `GetFileInfo` while Alice is writing, Bob will receive either the old version or the new version depending on whether Alice's write has completed and been reported. If Bob reads the chunk list right as Alice's write completes, Bob's sequential chunk download loop might fetch a mixture of old and new chunks if chunk versions are updated dynamically, as there is no snapshot isolation locking Bob's session to a single file snapshot.

#### Rationale Behind This Approach:
1. **Performance & Lock-Free Hot Paths**: Enforcing strict distributed locking or MVCC across masters and chunk servers would require a distributed lock manager (DLM) or a synchronized global timestamp oracle. This would heavily bottleneck parallel read/write performance by introducing synchronous coordination overhead.
2. **Separation of Concerns**: Keeping chunk servers simple. Chunk servers function as raw block stores that do not track file-level metadata or directory structures. They do not need to check with the Master during read cycles, preserving decoupled throughput.
3. **Optimistic Client-Side Conflict Copy Pattern**: In file synchronization workloads, concurrent writes on the same file path are rare. Resolving them optimistically at the client edge (by generating conflict copies) rather than pessimistically locking the cluster is a standard industry practice (similar to Dropbox or OneDrive) that keeps the system lightweight and WAN-resilient.

### Conflict Resolution for Offline Edits
Because sync clients operate asynchronously, concurrent modifications can occur when clients are offline.
1. When a client reconnects, the sync daemon compares the remote file version and checksum against its last-known sync state.
2. If `remote_info.file_version > local_previous_version` AND `remote_info.checksum != local_checksum`, a conflict is declared.
3. The daemon renames the local modified file to `<filename>.conflict.<timestamp>.<ext>` to preserve the local changes.
4. The daemon downloads the latest remote state from the cluster to write over the primary filename, keeping both files safe and readable.

### How SentinelFS Offline Support Differs from Nasuni:
- **Active Filer vs. Local watched folder**: Nasuni uses dedicated virtual edge appliances acting as active SMB/NFS file servers. They present the *entire* global namespace to clients (using metadata stubs for non-cached files) and handle offline operations via the virtual appliance's local directory state. SentinelFS, on the other hand, runs a client-side sync daemon monitoring a native local directory (e.g., ext4 or XFS). When offline, the user works directly on the local disk at native speed, but can only access files that are already physically present in that watched directory (no stub representation for remote-only files).
- **Metadata Resolution**: Nasuni edge appliances coordinate complex metadata reconciliations. SentinelFS handles offline changes by recording events in a metadata queue (`Offline Change Queue`) and resolving concurrent edits upon reconnection using a simple optimistic conflict copying model (renaming local changes to a `.conflict` copy and downloading the server version).

---

## 06 Choosing the storage setup (Single-Node vs Replicated Cluster)

SentinelFS accommodates developer sandboxes as well as replicated production environments.

| Deployment Mode | Master Topology | Chunk Server Topology | Best For | Trade-offs |
|---|---|---|---|---|
| **Single-Node** | 1 Master Node | 1 Chunk Server | Local testing, quick prototyping, MCP agent validation. | No tolerance for hardware failures. |
| **Replicated Cluster** | 3 Master Nodes (Raft group) | 3 Chunk Servers (Replication factor 3) | HA workloads, durability testing, network partition simulation. | Higher CPU/Memory overhead, network latency on consensus writes. |

---

## 07 Deployment layout for the starting site (Masters, Chunks, and Observability)

Here is how the roles map onto physical or virtual container pods in a standard SentinelFS deployment.

```
┌────────────────────────────────────────────────────────────────────────┐
│                              KUBERNETES PODS                           │
│                                                                        │
│  ┌──────────────────┐    ┌──────────────────┐    ┌──────────────────┐  │
│  │   master-pod-0   │    │   master-pod-1   │    │   master-pod-2   │  │
│  │   Master (Raft)  │    │   Master (Raft)  │    │   Master (Raft)  │  │
│  │  Port 50051 gRPC │    │  Port 50051 gRPC │    │  Port 50051 gRPC │  │
│  └────────┬─────────┘    └────────┬─────────┘    └────────┬─────────┘  │
│           │                       │                       │            │
│           └───────────────────────┼───────────────────────┘            │
│                                   ▼                                    │
│                             gRPC Control Path                          │
│                                   ▲                                    │
│                                   │                                    │
│  ┌────────────────────────────────┴─────────────────────────────────┐  │
│  │                         sentinelfs-client                        │  │
│  │               Local SSD Cache  ·  inotify Sync Daemon            │  │
│  └────────────────────────────────┬─────────────────────────────────┘  │
│                                   │                                    │
│                                   ▼                                    │
│                              gRPC Data Path                            │
│           ┌───────────────────────┼───────────────────────┐            │
│           │                       │                       │            │
│  ┌────────▼─────────┐    ┌────────▼─────────┐    ┌────────▼─────────┐  │
│  │   chunk-pod-0    │    │   chunk-pod-1    │    │   chunk-pod-2    │  │
│  │   Chunk Server   │    │   Chunk Server   │    │   Chunk Server   │  │
│  │  Port 50052 gRPC │    │  Port 50052 gRPC │    │  Port 50052 gRPC │  │
│  └──────────────────┘    └──────────────────┘    └──────────────────┘  │
└────────────────────────────────────────────────────────────────────────┘
```

- **Consensus Quorum**: 3 Master Pods run as a Kubernetes StatefulSet. If one master node crashes, the Raft group elects a new leader in milliseconds, keeping the storage cluster writable.
- **Data Durability**: 3 Chunk Server Pods with a replication factor of 3. If one chunk server node crashes, data reads remain uninterrupted via the remaining healthy replicas, and the Master automatically schedules re-replication to return to factor 3.
- **Observability Stack**: Prometheus scrapes the HTTP `/metrics` endpoints of all pods. Grafana displays real-time charts of read/write throughput, latency, replication health, and cache hits.

### Network Partition Behavior (Split-Brain Scenarios):
1. **Master Consensus Layer (Raft Partition)**:
   - In a 3-master configuration, if a partition splits the masters (e.g., Master-0 is isolated from Master-1 and Master-2):
     - The **majority partition** (Master-1 & Master-2) contains a quorum (2/3 nodes). It elects a leader and continues serving metadata write operations.
     - The **minority partition** (Master-0) cannot form a quorum, ceases leader authority, and rejects client mutations.
     - When the partition heals, Master-0 catches up automatically by replaying committed logs from the active leader.
2. **Chunk Replication Layer (Data Pipe Partition)**:
   - If a Chunk Server (e.g., ChunkServer-C) is partitioned from its write chain (`A -> B -> C`):
     - B cannot reach C to forward the `WriteChunk` RPC, causing the write pipeline to fail.
     - The client's write RPC returns an error. The client handles this by requesting a new chunk allocation from the Master.
     - The Master (after detecting C's network isolation via heartbeat timeouts) allocates a new pipeline chain composed exclusively of active, reachable chunk servers.
3. **Client Edge Layer (Client-to-Cluster Partition)**:
   - If a client is partitioned from the entire cluster, the local C++ sync daemon enters **offline mode**.
   - The user can still read and write existing files locally. The daemon records all write/delete filesystem events as metadata in the `Offline Change Queue`.
   - When the client's connection heals, the daemon drains the queue, syncing files with the Master and generating conflict copies for any concurrent updates.

---

## 08 Growing into the multi-site model

Stretching SentinelFS across multiple physical locations:
1. **Stretched Master Group**: The Raft Master nodes can be distributed across sites. Because metadata is small, WAN latency during Master updates is acceptable.
2. **Local Caching Edge**: Each remote branch runs a local sync daemon with a large SSD cache. Reads of hot documents are served at local disk speeds, crossing the WAN only for writes and cache misses.
3. **Replication Zones**: Chunk servers can be tagged with geographic zones, ensuring the master distributes chunk replicas across physical sites to survive total facility outages.

---

## 09 How SentinelFS compares to Nasuni — honestly

| Capability | Nasuni | SentinelFS (Our Project) |
|---|---|---|
| **Object store is source of truth** | Yes (Any cloud S3/Azure Blob) | **Yes** (Layer 1 Chunk Servers) |
| **Local Caching Edge** | Edge appliances | **Yes** (Client Daemon with local LRU cache) |
| **Global Namespace** | Yes | **Yes** (Shared master metadata server catalog) |
| **Global File Locking** | Yes | **No** (Unenforced at the storage layer; concurrent writes on the same path are managed via client-side conflict copy resolution) |
| **Snapshots & Versioning** | Yes (Continuous, write-once model) | **Yes** (Version history & metadata snapshot restores) |
| **Works Offline** | Yes (autonomous edge, reconciles later) | **Partial** (Queues changes locally; conflicts resolved upon reconnecting) |
| **Intelligent Operations** | Managed Cloud Ops portal | **Yes** (MCP-based Storage Health and Failure Diagnosis AI Agents) |
| **Cost & License** | Commercial Subscription | **Open Source** (C++ and Python prototype) |

---

## 10 The cross-cutting concerns you must not skip

- **Durability**: Relying on replication factor 3 protects against node failures but not directory deletions or malware. SentinelFS relies on **versioned metadata snapshot histories** to roll back files and counter ransomware or accidental deletions.
- **Metadata Security**: gRPC communication between the clients, masters, and chunk servers must use TLS certificates. Storage buckets require scoped access tokens.
- **Observability**: Prometheus tracking is critical. Monitoring `sentinelfs_under_replicated_chunks` and `sentinelfs_cache_hit_rate` acts as an early warning system for storage degradation.

---

## 11 Walk-through of a file read trajectory

To understand exactly how the software components coordinate, here is the complete trajectory of a read request:

### Assumed Setup:
An application requests to read a file from the SentinelFS cluster via `dfs_cli` (which calls the `DFSClient` C++ library).

```
1. Client CLI calls read_file("/reports/report.pdf")
     │
     ▼
2. DFSClient makes GetFileInfo gRPC call to Master Node
     │
     ▼
3. Master returns file metadata (size, version, and chunk list with IDs/locations)
     │
     ▼
4. For each chunk in the file:
     │
     ├──► Query local LRU Cache by chunk_id
     │      │
     │      ├──► Cache Hit? ──► Read data from local cache file
     │      │                   (Fast Path: ~1.20 ms latency)
     │      │
     │      └──► Cache Miss?
     │            │
     │            ▼
     │          Make ReadChunk gRPC call to Primary Chunk Server
     │            │
     │            ├──► If Primary fails, retry on Secondary replica server
     │            │
     │            ▼
     │          Receive raw chunk payload
     │            │
     │            ▼
     │          Check if payload is compressed (Zstd magic header 0x28B52FFD)
     │            │
     │            ├──► Yes: Decompress via zstd
     │            │
     │            └──► No: Use raw payload
     │            │
     │            ▼
     │          Save decompressed chunk to client LRU Cache
     │            │
     │            ▼
     │          Append chunk to local read buffer
     │
     ▼
5. DFSClient returns complete file data buffer to client CLI
```

### Role of each component during the read:

- **Client CLI (`cli.cpp`)**: Initiates the file request and outputs data to stdout or a file.
- **DFSClient (`dfs_client.cpp`)**: Drives the orchestration, makes gRPC requests to Master and Chunk servers, runs decompression, and interacts with the cache.
- **Master Node (`master_service`)**: Looks up metadata records in the namespace database and provides locations of replicas for each chunk ID.
- **LRUCache (`lru_cache.cpp`)**: Manages in-memory maps of cached chunk keys and reads/writes blocks to local disk cache files.
- **ZstdCompressor (`zstd_compressor.cpp`)**: Inspects chunk magic headers and decompresses data streams.
- **Chunk Servers (`chunk_service`)**: Expose the `ReadChunk` RPC, retrieving raw bytes from local disk drives.

### Unspecified Read Optimization Policies:
The architecture leaves several runtime optimization policies undefined, treating them as low-level implementation details:
- **Primary Selection**: How the primary chunk replica is selected or prioritized in the Master's response locations is not defined by the architecture.
- **Read Load-Balancing**: The system does not implement active client-side load-balancing across replicas; the client library simply queries the replica location list sequentially and stops at the first responding server.
- **No Parallel Fetching**: Chunks are processed and downloaded in a single-threaded sequential loop rather than concurrently using parallel thread pools.
