#include "sync/bandwidth_tracker.h"

#include <spdlog/spdlog.h>
#include <sstream>

namespace sentinelfs {
namespace sync {

void BandwidthTracker::record_upload(int64_t bytes, int chunks_total, int chunks_skipped) {
    bytes_uploaded_ += bytes;
    if (chunks_skipped > 0 && chunks_total > 0) {
        int64_t hypothetical = (bytes * chunks_total) / std::max(1, chunks_total - chunks_skipped);
        bytes_saved_ += std::max(int64_t{0}, hypothetical - bytes);
    }
}

void BandwidthTracker::record_full_sync(int64_t bytes) {
    full_syncs_++;
    bytes_uploaded_ += bytes;
    spdlog::info("[bandwidth] full sync uploaded {} bytes (total uploaded={})",
                 bytes, bytes_uploaded_.load());
}

void BandwidthTracker::record_delta_sync(int64_t bytes, int chunks_uploaded, int chunks_total) {
    delta_syncs_++;
    int chunks_skipped = chunks_total - chunks_uploaded;
    record_upload(bytes, chunks_total, chunks_skipped);
    spdlog::info("[bandwidth] delta sync: {}/{} chunks uploaded, {} bytes "
                 "(saved ~{} bytes vs full, total uploaded={})",
                 chunks_uploaded, chunks_total, bytes,
                 chunks_skipped > 0 ? (bytes * chunks_skipped / std::max(1, chunks_uploaded)) : 0,
                 bytes_uploaded_.load());
}

std::string BandwidthTracker::summary() const {
    std::ostringstream oss;
    oss << "bytes_uploaded=" << bytes_uploaded_.load()
        << " bytes_saved_estimate=" << bytes_saved_.load()
        << " full_syncs=" << full_syncs_.load()
        << " delta_syncs=" << delta_syncs_.load();
    return oss.str();
}

}  // namespace sync
}  // namespace sentinelfs
