# Enterprise Pivot Design: SentinelFS POSIX, Locking, and Encryption

This document defines the architecture modifications required to pivot SentinelFS from a basic folder-synchronization tool to a POSIX-compliant, globally locked, and encrypted enterprise file data platform.

---

## 1. POSIX-Compliant FUSE Client (Virtual Caching Layer)

> [!IMPORTANT]
> **Implementation Scope Note:**
> To streamline deployment and reduce external dependency overhead in container environments, the POSIX FUSE mount filesystem driver (`mount.sentinelfs`) is skipped/omitted in the current release. Instead, all caching, encryption, and locking operations are natively integrated directly into the C++ `DFSClient` library and the background sync daemon `DeltaSyncEngine`.

Instead of running an asynchronous background synchronization folder (which requires duplicating full file sizes locally and relies on `inotify` close-write events), the client mounts SentinelFS using **FUSE (Filesystem in Userspace)**.

```
┌─────────────────┐      POSIX Syscalls      ┌─────────────┐
│ Enterprise App  │ ───────────────────────> │ FUSE Driver │
└─────────────────┘                          └──────┬──────┘
                                                    │
                                                    ▼
┌──────────────────────────────────────────────────────────────────┐
│ SentinelFS C++ Client Daemon                                    │
│                                                                  │
│   ┌──────────────────┐  Cache Miss  ┌────────────────────────┐   │
│   │   LRU Cache      │ ───────────> │  Chunk Client (gRPC)   │   │
│   │ (10MB Local I/O) │              │ (Fetch 1MB Chunks)     │   │
│   └────────┬─────────┘              └───────────┬────────────┘   │
└────────────┼────────────────────────────────────┼────────────────┘
             │                                    │
             ▼                                    ▼
┌────────────────────────┐            ┌────────────────────────┐
│  Local Disk Storage    │            │  Remote Chunk Servers  │
└────────────────────────┘            └────────────────────────┘
```

### Syscall Interception Flow:

1. **`open(const char* path, int flags)`**:
   - The FUSE daemon intercepts the `open` call.
   - If the file is opened for writing, the client issues a gRPC request to the Master's **Lock Manager** to acquire an **Exclusive Write (EW) Lease** (see Section 2).
   - If the lease is denied (e.g., another client holds an active lock), the `open` call fails with `EACCES` or blocks depending on client mount settings.

2. **`read(int fd, void* buf, size_t size, off_t offset)`**:
   - The daemon calculates block boundaries based on the default **1 MB chunk size**:
     $$C_{start} = \lfloor \text{offset} / 1\text{MB} \rfloor, \quad C_{end} = \lfloor (\text{offset} + \text{size}) / 1\text{MB} \rfloor$$
   - For each chunk index, the daemon checks the local size-aware C++ LRU disk cache:
     - **Cache Hit:** Reads the data range directly from the local cached chunk.
     - **Cache Miss:** Lazily issues a `ReadChunk` RPC to the primary chunk server for *only* the missing 1 MB chunk, populates the LRU cache, and returns the requested byte buffer.
   - **Benefit:** A client machine can mount a 10 TB remote namespace while only using 10 MB of active cache space locally.

3. **`write(int fd, const void* buf, size_t size, off_t offset)`**:
   - Requires an active EW lease. 
   - Modifies only the affected 1 MB chunks inside the local cached directory, flagging them as dirty in a local SQLite/JSON transactional log.
   - Immediate feedback is returned to the user space application at POSIX speeds.

4. **`fsync(int fd)` / `close(int fd)`**:
   - Flushes all dirty local chunks to the chunk servers in parallel.
   - Once all block transfers are verified, the client sends a `ReportCompletedWrite` transaction to the Master metadata store to commit the version bump.

---

## 2. WAN-Optimized Lease-Based Distributed Locking

To prevent file branch conflicts (avoiding `.conflict` file duplication) without killing performance over a 100 ms WAN, we implement a **Hierarchical lease-based state machine**.

```
              ┌──────────────┐
              │   Unlocked   │
              └──────┬───────┘
                     │
         ┌───────────┴───────────┐
         │                       │
         ▼                       ▼
┌────────────────┐      ┌────────────────┐
│  Shared Read   │      │Exclusive Write │
│   (SR Lease)   │      │   (EW Lease)   │
└────────────────┘      └────────────────┘
```

### Lease States:
* **Shared Read (SR):** Multiple edge nodes can read the file simultaneously. Local caching is enabled.
* **Exclusive Write (EW):** Exactly one edge node can write to the file. All other local cache copies of this file are marked dirty/invalidated.

### The WAN-Optimized Optimization (Opportunistic Leases):
1. **Aggressive Client Caching:** When a client acquires an EW lease, it holds onto it even after closing the file, assuming it will perform further writes. 
2. **On-Demand Revocation (Lease Recalls):**
   - If User A in New York holds an EW lease on `budget.xlsx`, and User B in London opens the file for reading:
   - The Master receives London's SR lease request and suspends it.
   - The Master sends an **asynchronous lease recall** to New York.
   - New York's daemon intercepts the recall, flushes all modified dirty chunks of `budget.xlsx` to the storage cluster, invalidates its EW lease, and acknowledges the Master.
   - The Master grants SR leases to both New York and London.
3. **Lease TTL and Network Partitions:**
   - Leases have a **15-second TTL** renewed via periodic client heartbeats.
   - If a network partition occurs and London cannot reach the Master, London's local lease expires, and the FUSE driver locks local files to "Read-Only".
   - After the 15-second TTL expires without renewal, the Master safely revokes London's lease, allowing other nodes to write without split-brain risk.

---

## 3. Secure Data Plane (Zero-Knowledge Convergent Encryption)

To eliminate side-channel existence timing attacks (where an attacker guesses file hashes to see if they bypass upload) and secure data in transit/at rest:

```
Step 1: Hash raw chunk data to derive key
[ Raw Chunk C ] ───> [ SHA-256 ] ───> Key K = H(C)

Step 2: Encrypt chunk data using key
[ Raw Chunk C ] ───> [ AES-256 Encryption with K ] ───> [ Ciphertext E_K(C) ]

Step 3: Hash ciphertext to derive storage address
[ Ciphertext E_K(C) ] ───> [ SHA-256 ] ───> Storage Address = H(E_K(C))
```

### Protocol Steps:

1. **Message-Locked Key Derivation:**
   - The client computes the cryptographic key $K$ for a chunk $C$ by hashing the raw chunk content:
     $$K = \text{SHA-256}(C)$$
2. **Client-Side Encryption:**
   - The client encrypts $C$ locally using AES-256 with key $K$, creating ciphertext $E_K(C)$.
   - The block storage address is computed from the encrypted data:
     $$\text{Address} = \text{SHA-256}(E_K(C))$$
   - **Zero-Knowledge Multi-Tenancy:** The key $K$ is wrapped (encrypted) using the tenant's private root key ($K_{tenant}$). The encrypted key $E_{K_{tenant}}(K)$ is stored in the Raft metadata file log.

3. **Secure Write-Bypass Verification:**
   - The client checks if $\text{Address}$ exists on the Master chunk catalog.
   - **Preventing the Existence Attack:** The Master **only** acknowledges write-bypass if the requesting client can prove authorization to access the target file's metadata scope (by verifying their tenant token).
   - If unauthorized, the Master returns `PERMISSION_DENIED`, making it impossible for attackers to probe the global deduplication database for arbitrary hashes.

---

## 4. Re-Evaluating Layer 3 (Determinism vs. Supervision)

Layer 3 (AI / MCP agent) is strictly decoupled from the low-latency system core to preserve absolute determinism:

* **Core Diagnostics:** Heartbeat timeouts, replication recovery, routing adjustments, and caching are coded in C++ as highly optimized, mathematically provable loops inside the Master.
* **Supervision Layer:** The MCP agent serves exclusively as a **declarative audit interface**. It translates high-level operator intents (e.g., *"What is our projected disk storage runout date based on the last 30 days?"*) into series of deterministic API queries, presenting reports without injecting non-deterministic behavior into the C++ runtime.
