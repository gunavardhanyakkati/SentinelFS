#include "sync/sync_config.h"

#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace sentinelfs {
namespace sync {

SyncConfig load_sync_config(const std::string& path) {
    std::ifstream f(path);
    if (!f.is_open()) {
        throw std::runtime_error("Cannot open sync config: " + path);
    }

    nlohmann::json j;
    f >> j;

    SyncConfig cfg;
    cfg.watch_directory = j.at("watch_directory").get<std::string>();
    cfg.remote_prefix = j.value("remote_prefix", "/");
    cfg.master_address = j.value("master_address", "localhost:50051");
    cfg.chunk_size_bytes = j.value("chunk_size_bytes", 8 * 1024 * 1024);
    cfg.queue_file = j.value("queue_file", "/tmp/sentinelfs/sync_queue.json");
    cfg.state_file = j.value("state_file", "/tmp/sentinelfs/sync_state.json");
    cfg.cache_dir = j.value("cache_dir", "/tmp/sentinelfs-cache");
    cfg.cache_size_bytes = j.value("cache_size_bytes", (int64_t)100 * 1024 * 1024);
    cfg.enable_compression = j.value("enable_compression", true);
    cfg.sync_interval_ms = j.value("sync_interval_ms", 2000);
    cfg.timeout_ms = j.value("timeout_ms", 10000);
    cfg.max_retries = j.value("max_retries", 5);
    return cfg;
}

}  // namespace sync
}  // namespace sentinelfs
