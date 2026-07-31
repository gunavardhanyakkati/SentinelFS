#pragma once

#include "master/chunk_manager.h"

#include <atomic>
#include <cstdint>
#include <thread>

namespace sentinelfs {

// Active re-replication: copies under-replicated chunks to healthy servers.
class ReplicationManager {
public:
    ReplicationManager(dfs::master::ChunkManager* chunks, int64_t chunk_size_bytes);

    void start(int interval_ms);
    void stop();

    int64_t replications_completed() const { return completed_.load(); }
    int64_t replications_failed() const { return failed_.load(); }
    int replications_in_progress() const { return in_progress_.load(); }

private:
    void loop(int interval_ms);
    bool replicate_one(const dfs::master::UnderReplicatedChunk& chunk);

    dfs::master::ChunkManager* chunks_;
    int64_t chunk_size_bytes_;

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<int64_t> completed_{0};
    std::atomic<int64_t> failed_{0};
    std::atomic<int> in_progress_{0};
};

}  // namespace sentinelfs
