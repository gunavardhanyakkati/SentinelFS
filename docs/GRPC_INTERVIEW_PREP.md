# SENTINELFS gRPC INTERVIEW PREPARATION GUIDE

This document serves as a comprehensive technical guide explaining gRPC, Protocol Buffers, HTTP/2 internals, and how they are implemented within SentinelFS. Use this guide to ace deep-dive systems programming and distributed systems design interviews.

---

## 1. gRPC & HTTP/2 Core Concepts

### gRPC vs. REST (HTTP/1.1)

| Feature | REST (HTTP/1.1) | gRPC (HTTP/2) |
| :--- | :--- | :--- |
| **Protocol** | HTTP/1.1 (typically) | HTTP/2 (required) |
| **Payload Format** | Plaintext (JSON, XML, HTML) | Binary (Protocol Buffers) |
| **Contract** | Loose (OpenAPI/Swagger is optional) | Strict (defined in `.proto` files) |
| **Streaming** | Request-Response model only (WebSockets for bi-directional) | Unary, Client-streaming, Server-streaming, Bi-directional |
| **Performance** | High serialization & parsing overhead; high bandwidth | Low overhead; highly optimized binary packaging |
| **Multiplexing** | Head-of-line blocking on connections | Fully multiplexed over a single TCP connection |

---

### HTTP/2 Internals Explained

gRPC gets its performance, streaming, and multiplexing capabilities directly from the underlying **HTTP/2 transport layer**.

```
+-------------------------------------------------------------+
|                        Application Layer                    |
|                (MasterService, ChunkService, etc.)          |
+-------------------------------------------------------------+
|                          gRPC Core                          |
+-------------------------------------------------------------+
|                        HTTP/2 Layer                         |
|   +-----------------------------------------------------+   |
|   |                    HPACK Headers                    |   |
|   +-----------------------------------------------------+   |
|   |  Streams (Stream 1, Stream 3, Stream 5...)          |   |
|   |  +-----------------------------------------------+  |   |
|   |  | Frames (HEADERS, DATA, SETTINGS, RST_STREAM)   |  |   |
|   |  +-----------------------------------------------+  |   |
|   +-----------------------------------------------------+   |
+-------------------------------------------------------------+
|                          TCP Socket                         |
+-------------------------------------------------------------+
```

1.  **Binary Framing Layer:**
    *   HTTP/1.1 transmits messages as plaintext strings separated by carriage returns.
    *   HTTP/2 breaks down all communication into **Frames**—the smallest units of communication (e.g., `HEADERS` frames, `DATA` frames, `SETTINGS` frames, and control frames like `PING` or `RST_STREAM`). Each frame has an 8-byte header pointing to its stream ID.
2.  **Multiplexing over a Single TCP Connection:**
    *   In HTTP/1.1, a client needs multiple TCP connections to run parallel requests, and it suffers from **Head-of-Line (HoL) Blocking**—if a request is delayed, all subsequent requests queued on that TCP connection are blocked.
    *   HTTP/2 introduces **Streams**: logical, bidirectional paths within a single TCP connection. Many streams can run concurrently over the same TCP socket. Frames from different streams are interleaved and sent down the socket, completely solving TCP-level pipeline blocking at the application level.
3.  **HPACK Header Compression:**
    *   HTTP headers (like `User-Agent`, cookie paths, etc.) are highly repetitive. HPACK uses a static table (of common headers) and a dynamic table (built during the session) to compress headers. It also uses **Huffman Encoding** for custom string values, reducing payload size by up to 85% for metadata-heavy RPCs.
4.  **Flow Control (Window Size):**
    *   HTTP/2 uses credit-based flow control at both the stream level and the connection level. The receiver advertises a buffer window size (via `SETTINGS` frames). The sender cannot send more bytes than this window allows until the receiver sends a `WINDOW_UPDATE` frame, preventing fast senders from overwhelming slow receivers' memory buffers.

---

## 2. Protocol Buffers (Protobuf) Deep Dive

### How Protobuf Serialization Works

Unlike JSON, which serializes data into readable strings (e.g., `{"chunk_id": "c123", "version": 5}`), Protobuf serializes messages into a dense, binary stream.

```
       JSON (Plaintext ASCII)                    Protobuf Binary Stream (Hex)
+-------------------------------+              +------------------------------+
| {"chunk_id":"c123","version":5|  =========>  | 0a 04 63 31 32 33 10 05      |
+-------------------------------+              +------------------------------+
```

*   **Tag-Length-Value (TLV) Encoding:**
    *   Protobuf does not store field names (like `chunk_id` or `version`) in the binary payload. Instead, it packages fields as a series of key-value pairs.
    *   The binary key is a combination of the **Field Number** (from the `.proto` file) and the **Wire Type** (how the data is formatted: varint, 64-bit, length-delimited, etc.).
    *   Formula for the key tag: `(field_number << 3) | wire_type`.
*   **Varints (Variable-Length Quantity):**
    *   Standard integers in C++ consume 4 or 8 bytes. Protobuf uses **Varints** to serialize integers.
    *   Each byte has a **Most Significant Bit (MSB)** set to `1` if more bytes follow, and `0` for the final byte. The remaining 7 bits store the binary value in 2's complement (little-endian).
    *   *Example:* The integer `5` fits in one byte (`00000101` where MSB is 0). The integer `300` requires two bytes (`10101100 00000010`). This saves massive bandwidth for small counters or version numbers.

### Schema Evolution & Compatibility Rules

*   **Rule 1: Never change a field number tag.** Once assigned (e.g., `string chunk_id = 1;`), that number is the unique binary identifier. Changing it breaks compatibility.
*   **Rule 2: Keep wire types compatible.** You cannot change a field type from `int32` to `string` because they use different wire types (Varint vs. Length-delimited), making decoding fail.
*   **Rule 3: Deprecating fields.** If a field (like `wrapped_key`) is no longer needed, mark it as `reserved` in the proto. This prevents future developers from reusing that tag number and corrupting old data archives.
*   **Default Values:** Protobuf 3 does not serialize default values (e.g., `0`, `false`, `""`). If a boolean is `false`, it is completely omitted from the wire, reducing payload size.

---

## 3. Channels, Stubs, Lifecycle, & Threading

In gRPC, understanding connections and thread management is essential to avoid resource leaks and deadlocks.

### Channel vs. Stub

*   **Channel:** Represents a long-lived logical connection to an endpoint (like a master node address). Under the hood, a Channel manages:
    *   TCP sockets and connection handshakes.
    *   Name resolution (DNS/Consul).
    *   Subchannels and physical connections to backend replicas.
    *   Load-balancing policies (Round Robin, pick first).
    *   *Channels are heavy and thread-safe; you should create one channel per host and reuse it.*
*   **Stub:** A client-side wrapper class generated from the proto service definition. It provides the RPC methods (e.g., `CreateFile`). Stubs are lightweight, keep pointer references to their parent Channel, and are thread-safe to call in C++.

### Connection States (Lifecycle)

A gRPC channel transitions through five lifecycle states:

```
    [ IDLE ] --(starts connecting)--> [ CONNECTING ]
       ^                                    |
       |                               (success)
   (inactive)                               v
       |                                [ READY ]
       |                                    |
       +--(network drops / timeout)---------+
       |                                    |
       |                                (failure)
       |                                    v
       +---------------------------- [ TRANSIENT_FAILURE ]
                                            |
                                       (shutdown)
                                            v
                                       [ SHUTDOWN ]
```

1.  **IDLE:** Channel has no active calls and no TCP connections are open.
2.  **CONNECTING:** Channel is resolving names, establishing a TCP handshake, or performing TLS negotiation.
3.  **READY:** Connection is established and healthy; RPC calls are actively routed here.
4.  **TRANSIENT_FAILURE:** TCP connection dropped or handshake timed out. The channel will automatically trigger exponential backoff before trying to reconnect.
5.  **SHUTDOWN:** Channel is explicitly closed and all resources are reclaimed.

### Threading Models (C++ Synchronous vs. Asynchronous)

*   **Synchronous gRPC (Used by SentinelFS Client/Servers):**
    *   Easy to write and debug.
    *   Calling `master_stub_->AcquireLease(...)` blocks the calling thread until the server responds or a deadline is reached.
    *   Internally, gRPC maintains a thread pool to handle background HTTP/2 socket read/writes, but application threads block on synchronization primitives (mutexes/condition variables).
*   **Asynchronous gRPC (Completion Queues):**
    *   Uses a **Completion Queue (`grpc::CompletionQueue`)** which wraps an event loop (epoll under the hood on Linux).
    *   Allows handling thousands of concurrent requests with a tiny thread pool by registering callback tags and calling `cq.Next()` when async operations finish. Excellent for high-performance scale but significantly more complex to coordinate in C++.

---

## 4. How SentinelFS Implements gRPC

SentinelFS divides its operations into four protobuf interfaces located under [layer1/base-storage/proto/](file:///c:/Users/Gunavardhan/SentinelFS/layer1/base-storage/proto/):

```
                                +-----------------------------+
                                |          DFS Client         |
                                +-----------------------------+
                                   /           |           \
                                  /            |            \
                 MasterService   /             |             \   ChunkService
                  (gRPC Unary)  /              |              \  (gRPC Unary)
                               /               |               \
                              v                |                v
                    +------------+             |             +-------------+
                    |   Master   |             |             | ChunkServer |
                    +------------+             |             +-------------+
                          ^                    |                    ^
                          |                    v                    |
                          |               ChunkService              |
                     RaftService         (gRPC Heartbeat)           |
                   (gRPC Consens.)             |                    |
                          |                    |                    |
                          v                    v                    |
                    +------------+ ---------------------------------+
                    | Master (P) |
                    +------------+
```

### 1. `MasterService` ([master.proto](file:///c:/Users/Gunavardhan/SentinelFS/layer1/base-storage/proto/master.proto))
Manages metadata queries, file system namespace operations, and cluster heartbeats. All calls are **Unary RPCs** (single request, single response):

*   **Client Operations:**
    *   `CreateFile`, `DeleteFile`, `Mkdir`: Modifies the LevelDB namespace on the Master leader.
    *   `GetFileInfo`, `ListDirectory`: Reads namespace directory structures.
    *   `AllocateChunk`: Requests target chunk server addresses to write.
    *   `GetChunkLocations`: Resolves chunk server locations to perform downloads.
    *   `ReportCompletedWrite`: Commits a chunk version pointer into the Master catalog once a write succeeds.
    *   `ListFileVersions`, `RestoreFileVersion`: Performs snapshot operations.
*   **ChunkServer Operations:**
    *   `Heartbeat`: Called by ChunkServers every few seconds to report active status, disk metrics, and chunk collections for Garbage Collection (GC).

---

### 2. `ChunkService` ([chunk.proto](file:///c:/Users/Gunavardhan/SentinelFS/layer1/base-storage/proto/chunk.proto))
Handles high-throughput data payload read/writes and replication.

*   `ReadChunk(ReadChunkRequest)`: Downloads raw chunk bytes (`bytes data`) using offsets.
*   `WriteChunk(WriteChunkRequest)`: Uploads chunk data. This RPC supports a custom parameter `repeated ChunkServerLocation forward_to`.
*   `ReplicateChunk(ReplicateChunkRequest)`: Copy operations invoked by the Master when fixing under-replicated chunks.

#### SentinelFS Write Pipeline: Chain Replication
When writing a chunk, SentinelFS implements **Chain Replication** using `forward_to` in gRPC:

```
+------------+  WriteChunk(forward_to: [CS1, CS2])   +----------------+
| Client     | ====================================> | ChunkServer A  |
+------------+                                       +----------------+
                                                             || WriteChunk(forward_to: [CS2])
                                                             v
                                                     +----------------+
                                                     | ChunkServer B  |
                                                     +----------------+
                                                             || WriteChunk(forward_to: [])
                                                             v
                                                     +----------------+
                                                     | ChunkServer C  |
                                                     +----------------+
```

1.  The client issues `AllocateChunk` to the Master, which returns a list of target ChunkServers: `[A, B, C]`.
2.  The client sends a `WriteChunk` request containing data to the first server in the chain (**A**). The argument `forward_to` is populated with `[B, C]`.
3.  **A** writes the data to its local disk. It then opens a gRPC client channel to **B**, forwarding the request with `forward_to` updated to `[C]`.
4.  **B** writes the data and forwards it to **C** with `forward_to` empty.
5.  **C** writes to disk and returns success.
6.  The confirmations propagate back up the chain (**C** $\to$ **B** $\to$ **A** $\to$ Client), ensuring strong consistency before the client calls `ReportCompletedWrite`.

---

### 3. `RaftService` ([raft.proto](file:///c:/Users/Gunavardhan/SentinelFS/layer1/base-storage/proto/raft.proto))
Used internally between Master nodes to maintain metadata synchronization and leader consensus.

*   `RequestVote(RequestVoteRequest)`: Executed during election timeouts to vote for a new leader candidate.
*   `AppendEntries(AppendEntriesRequest)`: Replicates metadata operations (like file creation or deletion) across followers, and acts as a heartbeat message to maintain leader status.

---

## 5. Critical Interview Q&A (Troubleshooting & Optimization)

### Q1: What happens if a connection drops mid-RPC? How does gRPC handle it, and how does SentinelFS ensure it is safe?
*   **gRPC Status:** The RPC returns a `grpc::Status` with error code `UNAVAILABLE` or `DEADLINE_EXCEEDED`.
*   **At-Most-Once vs. At-Least-Once:** gRPC does not guarantee that a failed call did not execute on the server (e.g., the server might have processed the request, but the connection dropped before sending the response).
*   **SentinelFS Safeguards (Idempotency):**
    *   Metadata mutations are designed to be **idempotent**. For example, calling `CreateFile` on a file path that was already successfully created simply returns `OK` or `ALREADY_EXISTS`, preventing duplicate resource states.
    *   Every chunk write carries a specific `ChunkHandle` containing a unique ID. If a client retries a `WriteChunk` call due to a network timeout, the ChunkServer overwrites the exact file ID instead of creating duplicate storage nodes.

### Q2: How do you optimize large payloads in gRPC? If you need to send a 50MB file, what is the best approach?
*   **The Problem:** Default gRPC message limit is **4MB**. Exceeding it returns `RESOURCE_EXHAUSTED`. Large messages also block TCP multiplexing on the same connection, causing latency spikes for smaller requests.
*   **Solution 1: Streaming & Chunking (Preferred):**
    *   Break down the file into small, manageable blocks (e.g., 1MB chunks, similar to SentinelFS's core storage model).
    *   Use a client-streaming or server-streaming RPC so that blocks are sent incrementally. This keeps memory footprints low and keeps other channels responsive.
*   **Solution 2: Adjusting Max Message Size:**
    *   If unary calls are necessary, override the default limits on the Channel/Server options using `grpc::ChannelArguments`:
        ```cpp
        grpc::ChannelArguments args;
        args.SetMaxReceiveMessageSize(100 * 1024 * 1024); // 100MB
        ```
*   **Solution 3: Compression:**
    *   Enable built-in compression algorithms on the gRPC channel, such as gzip or Deflate:
        ```cpp
        ctx.set_compression_algorithm(GRPC_COMPRESS_GZIP);
        ```
    *   *Note:* SentinelFS performs custom compression using high-speed ZStandard (`zstd`) on raw chunks *before* calling gRPC, which reduces both payload size and serialization overhead.

### Q3: How do you configure and handle deadlines in C++ gRPC? Why are they important?
*   **Why Deadlines are Critical:** By default, gRPC has no timeout. If a network partition occurs, client threads could block indefinitely, exhausting application threads and freezing the UI.
*   **Implementation:** Always set a deadline on `grpc::ClientContext` before launching an RPC:
    ```cpp
    grpc::ClientContext context;
    auto deadline = std::chrono::system_clock::now() + std::chrono::milliseconds(5000);
    context.set_deadline(deadline);
    ```
*   **Handling on the Server:** Server handlers should actively monitor the client context's cancellation status. If `context.IsCancelled()` returns `true`, the server should abort database writes or disk processing immediately to reclaim resources.

### Q4: How do you debug gRPC issues in production?
*   **gRPC Environmental Variables:** Run the executable with verbose environment logging:
    ```bash
    export GRPC_VERBOSITY=DEBUG
    export GRPC_TRACE=http,tcp,connectivity_state
    ```
*   **Error Details:** Standard `status.error_message()` might be vague. Enable metadata exchange to pass detailed trace IDs or application-level stack traces in the headers:
    ```cpp
    context.AddTrailingMetadata("error-detail", "LevelDB write failure: disk full");
    ```

### Q5: How do keepalives prevent connection loss through firewalls or load balancers?
*   Many cloud firewalls terminate inactive TCP channels after 5 minutes of silence.
*   **gRPC Keepalives** send periodic HTTP/2 `PING` frames to keep TCP channels active.
*   **Configuration:**
    ```cpp
    grpc::ChannelArguments args;
    args.SetInt(GRPC_ARG_KEEPALIVE_TIME_MS, 60000);     // Ping every 60s
    args.SetInt(GRPC_ARG_KEEPALIVE_TIMEOUT_MS, 10000); // Wait 10s for response
    ```

---

## 6. Interview Checklist: Key Terms to Know

- [ ] **HTTP/2 Binary Framing:** Breaking down headers and payloads into frame packets.
- [ ] **Multiplexing:** Routing multiple requests (streams) over a single TCP connection concurrently.
- [ ] **HPACK:** State-based header compression.
- [ ] **Varint Serialization:** Compact integer storage based on MSB markers.
- [ ] **Channel / Subchannel / Stub:** The connection, resolver, and client API class structures.
- [ ] **Chain Replication:** Pipeling writes sequentially through server nodes using gRPC arguments.
- [ ] **Deadlines vs. Timeouts:** Absolute time markers that prevent execution locks.
- [ ] **Idempotent Operations:** Actions that produce the same system state even if repeated multiple times.
