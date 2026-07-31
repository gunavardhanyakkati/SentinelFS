#pragma once

#include "client/dfs_client.h"
#include "sync/bandwidth_tracker.h"
#include "sync/sync_config.h"
#include "sync/sync_state.h"
#include "cache/lru_cache.h"            // SentinelFS M4
#include "compression/zstd_compressor.h" // SentinelFS M4

#include <memory>
#include <string>
#include <vector>

namespace sentinelfs {
namespace sync {

struct SyncResult {
    bool success = false;
    bool used_delta = false;
    int chunks_total = 0;
    int chunks_uploaded = 0;
    int chunks_deduplicated = 0;      // SentinelFS M3
    int64_t bytes_uploaded = 0;
    int64_t bytes_deduplicated = 0;    // SentinelFS M3
    std::string error;
};

// Chunk-level delta synchronization against Layer 1 storage.
class DeltaSyncEngine {
public:
    DeltaSyncEngine(SyncConfig config, SyncStateStore& state, BandwidthTracker& bandwidth);

    bool is_online() const;
    std::string local_to_remote(const std::string& local_path) const;

    SyncResult sync_upsert(const std::string& local_path, const std::string& remote_path);
    bool sync_delete(const std::string& remote_path);
    
    // Expose cache metrics
    cache::LRUCache& cache() { return cache_; } // SentinelFS M4

private:
    struct ChunkView {
        int64_t index = 0;
        std::string data;
        std::string hash;
    };

    std::vector<ChunkView> chunk_file(const std::string& data) const;
    bool ensure_remote_parents(const std::string& remote_path);
    bool upload_chunk(const std::string& remote_path, const ChunkView& chunk, bool& out_deduped);

    SyncConfig config_;
    SyncStateStore& state_;
    BandwidthTracker& bandwidth_;
    cache::LRUCache cache_;           // SentinelFS M4
    std::unique_ptr<dfs::client::DFSClient> client_;
};

}  // namespace sync
}  // namespace sentinelfs
