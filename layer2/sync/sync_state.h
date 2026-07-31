#pragma once

#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace sentinelfs {
namespace sync {

// Per-file chunk hash snapshot from the last successful sync.
struct FileSyncState {
    int64_t file_size = 0;
    std::vector<std::string> chunk_hashes;
    int64_t file_version = 0;         // SentinelFS M3
    std::string checksum;              // SentinelFS M3
};

class SyncStateStore {
public:
    explicit SyncStateStore(std::string path);

    FileSyncState get(const std::string& remote_path) const;
    void put(const std::string& remote_path, const FileSyncState& state);
    void remove(const std::string& remote_path);
    void load();
    void save() const;

private:
    std::string path_;
    mutable std::mutex mutex_;
    std::map<std::string, FileSyncState> files_;
};

}  // namespace sync
}  // namespace sentinelfs
