#pragma once

#include <string>
#include <vector>
#include <map>
#include <set>
#include <mutex>
#include <shared_mutex>
#include <optional>
#include <chrono>
#include <cstdint>

namespace dfs {
namespace master {

struct ChunkServerInfo {
    std::string server_id;
    std::string address;
    int64_t available_space = 0;
    int32_t num_chunks = 0;
    std::set<std::string> chunk_ids;
    std::chrono::steady_clock::time_point last_heartbeat;
    bool alive = true;
};

struct ChunkMetadata {
    std::string chunk_id;
    int64_t version = 1;
    std::set<std::string> server_ids;  // which chunk servers hold this chunk
    std::string checksum;              // SentinelFS M1
    int32_t dedup_ref_count = 0;       // SentinelFS M1 (M3 defaults to 0, incremented on assign)
    bool compression_enabled = false;  // SentinelFS M1
};

struct UnderReplicatedChunk {
    std::string chunk_id;
    int64_t version = 0;
    int live_replicas = 0;
    int target_replicas = 0;
    std::vector<std::pair<std::string, std::string>> sources;  // live (server_id, address)
};

// Manages chunk-to-server mapping and chunk server health
class ChunkManager {
public:
    explicit ChunkManager(int replication_factor = 3);

    // Chunk server management
    void register_chunk_server(const std::string& server_id, const std::string& address);
    void handle_heartbeat(const std::string& server_id,
                         int64_t available_space,
                         int32_t num_chunks,
                         const std::vector<std::string>& chunk_ids);
    void check_dead_servers(int timeout_ms = 15000);
    std::vector<std::string> get_live_servers() const;

    // Chunk allocation: pick servers for a new chunk
    struct AllocationResult {
        std::string chunk_id;
        int64_t version;
        std::vector<std::pair<std::string, std::string>> locations;  // (server_id, address)
    };

    AllocationResult allocate_chunk();

    // Get locations for an existing chunk
    std::vector<std::pair<std::string, std::string>> get_chunk_locations(const std::string& chunk_id) const;
    int64_t get_chunk_version(const std::string& chunk_id) const;

    // Record that a chunk is stored on a server
    void add_chunk_location(const std::string& chunk_id, const std::string& server_id);
    void remove_chunk(const std::string& chunk_id);
    void set_chunk_checksum(const std::string& chunk_id, const std::string& checksum);

    // SentinelFS M3 — Deduplication & GC support
    std::string get_chunk_by_checksum(const std::string& checksum) const;
    void increment_ref(const std::string& chunk_id);
    void decrement_ref(const std::string& chunk_id);
    std::vector<std::string> get_chunks_to_delete_for_server(const std::string& server_id, const std::vector<std::string>& reported_chunks);

    // SentinelFS M1 — re-replication support
    std::vector<UnderReplicatedChunk> get_under_replicated_chunks() const;
    std::optional<std::pair<std::string, std::string>> pick_replica_target(
        const std::string& chunk_id) const;
    int count_live_servers() const;
    int count_total_servers() const;
    int count_chunks() const;
    int count_under_replicated() const;

    // Serialization
    std::string serialize_chunk_meta() const;
    void deserialize_chunk_meta(const std::string& data);

private:
    int replication_factor_;
    mutable std::shared_mutex servers_mutex_;
    mutable std::shared_mutex chunks_mutex_;
    std::map<std::string, ChunkServerInfo> servers_;   // server_id -> info
    std::map<std::string, ChunkMetadata> chunks_;      // chunk_id -> metadata

    mutable std::mutex retired_mutex_;
    std::set<std::string> retired_chunks_;                      // SentinelFS M3
    std::map<std::string, std::string> checksum_to_chunk_id_;  // SentinelFS M3
};

}  // namespace master
}  // namespace dfs
