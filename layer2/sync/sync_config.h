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
    std::string tenant_root_key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    std::string client_owner = "system";
    std::string client_id = "client-default";
};

SyncConfig load_sync_config(const std::string& path);

}  // namespace sync
}  // namespace sentinelfs
