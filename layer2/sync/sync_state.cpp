#include "sync/sync_state.h"
#include "common/utils.h"

#include <fstream>
#include <nlohmann/json.hpp>

namespace sentinelfs {
namespace sync {

SyncStateStore::SyncStateStore(std::string path) : path_(std::move(path)) {}

FileSyncState SyncStateStore::get(const std::string& remote_path) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = files_.find(remote_path);
    if (it == files_.end()) return {};
    return it->second;
}

void SyncStateStore::put(const std::string& remote_path, const FileSyncState& state) {
    std::lock_guard<std::mutex> lock(mutex_);
    files_[remote_path] = state;
}

void SyncStateStore::remove(const std::string& remote_path) {
    std::lock_guard<std::mutex> lock(mutex_);
    files_.erase(remote_path);
}

void SyncStateStore::load() {
    std::lock_guard<std::mutex> lock(mutex_);
    files_.clear();

    std::ifstream f(path_);
    if (!f.is_open()) return;

    nlohmann::json j;
    f >> j;
    for (auto& [path, entry] : j.items()) {
        FileSyncState st;
        st.file_size = entry.value("file_size", (int64_t)0);
        st.file_version = entry.value("file_version", (int64_t)0);
        st.checksum = entry.value("checksum", "");
        if (entry.contains("chunk_hashes")) {
            for (auto& h : entry["chunk_hashes"]) {
                st.chunk_hashes.push_back(h.get<std::string>());
            }
        }
        files_[path] = std::move(st);
    }
}

void SyncStateStore::save() const {
    std::lock_guard<std::mutex> lock(mutex_);
    nlohmann::json j = nlohmann::json::object();
    for (auto& [path, st] : files_) {
        nlohmann::json entry;
        entry["file_size"] = st.file_size;
        entry["file_version"] = st.file_version;
        entry["checksum"] = st.checksum;
        entry["chunk_hashes"] = st.chunk_hashes;
        j[path] = entry;
    }

    dfs::utils::ensure_directory(dfs::utils::parent_path(path_));
    std::ofstream f(path_);
    if (f.is_open()) {
        f << j.dump(2);
    }
}

}  // namespace sync
}  // namespace sentinelfs
