#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace sentinelfs {
namespace sync {

// Tracks bytes uploaded and sync statistics for Milestone 2 demos.
class BandwidthTracker {
public:
    void record_upload(int64_t bytes, int chunks_total, int chunks_skipped);
    void record_full_sync(int64_t bytes);
    void record_delta_sync(int64_t bytes, int chunks_uploaded, int chunks_total);

    int64_t bytes_uploaded() const { return bytes_uploaded_.load(); }
    int64_t bytes_saved() const { return bytes_saved_.load(); }
    int64_t delta_syncs() const { return delta_syncs_.load(); }
    int64_t full_syncs() const { return full_syncs_.load(); }

    std::string summary() const;

private:
    std::atomic<int64_t> bytes_uploaded_{0};
    std::atomic<int64_t> bytes_saved_{0};
    std::atomic<int64_t> delta_syncs_{0};
    std::atomic<int64_t> full_syncs_{0};
    mutable std::mutex log_mutex_;
};

}  // namespace sync
}  // namespace sentinelfs
