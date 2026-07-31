#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace sentinelfs {
namespace sync {

enum class ChangeType {
    Upsert,  // create or modify
    Delete
};

struct ChangeEvent {
    ChangeType type = ChangeType::Upsert;
    std::string local_path;
    std::string remote_path;
    int64_t timestamp_ms = 0;
    int retries = 0;
};

// Persistent offline queue (JSON on disk).
class ChangeQueue {
public:
    explicit ChangeQueue(std::string path);

    void push(ChangeEvent event);
    std::vector<ChangeEvent> snapshot() const;
    void replace(const std::vector<ChangeEvent>& remaining);
    size_t size() const;
    void load();
    void save() const;

private:
    std::string path_;
    mutable std::mutex mutex_;
    std::vector<ChangeEvent> events_;
};

}  // namespace sync
}  // namespace sentinelfs
