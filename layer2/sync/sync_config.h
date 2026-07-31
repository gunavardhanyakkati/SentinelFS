#pragma once

#include <cstdint>
#include <string>

namespace sentinelfs {
namespace sync {

struct SyncConfig {
    std::string watch_directory;
    std::string remote_prefix = "/";
    std::string master_address = "localhost:50051";
    int64_t chunk_size_bytes = 8 * 1024 * 1024;
    std::string queue_file = "/tmp/sentinelfs/sync_queue.json";
    std::string state_file = "/tmp/sentinelfs/sync_state.json";
    std::string cache_dir = "/tmp/sentinelfs-cache";          // SentinelFS M4
    int64_t cache_size_bytes = 100 * 1024 * 1024;             // SentinelFS M4 (100MB)
    bool enable_compression = true;                          // SentinelFS M4
    int sync_interval_ms = 2000;
    int timeout_ms = 10000;
    int max_retries = 5;
};

SyncConfig load_sync_config(const std::string& path);

}  // namespace sync
}  // namespace sentinelfs
