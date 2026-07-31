#include "sync/change_queue.h"

#include "common/utils.h"

#include <fstream>
#include <nlohmann/json.hpp>

namespace sentinelfs {
namespace sync {

namespace {

std::string type_to_string(ChangeType t) {
    return t == ChangeType::Delete ? "delete" : "upsert";
}

ChangeType type_from_string(const std::string& s) {
    return s == "delete" ? ChangeType::Delete : ChangeType::Upsert;
}

}  // namespace

ChangeQueue::ChangeQueue(std::string path) : path_(std::move(path)) {}

void ChangeQueue::push(ChangeEvent event) {
    if (event.timestamp_ms == 0) {
        event.timestamp_ms = dfs::utils::now_ms();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    events_.push_back(std::move(event));
}

std::vector<ChangeEvent> ChangeQueue::snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return events_;
}

void ChangeQueue::replace(const std::vector<ChangeEvent>& remaining) {
    std::lock_guard<std::mutex> lock(mutex_);
    events_ = remaining;
}

size_t ChangeQueue::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return events_.size();
}

void ChangeQueue::load() {
    std::lock_guard<std::mutex> lock(mutex_);
    events_.clear();

    std::ifstream f(path_);
    if (!f.is_open()) return;

    nlohmann::json j;
    f >> j;
    if (!j.is_array()) return;

    for (auto& item : j) {
        ChangeEvent ev;
        ev.type = type_from_string(item.value("type", "upsert"));
        ev.local_path = item.value("local_path", "");
        ev.remote_path = item.value("remote_path", "");
        ev.timestamp_ms = item.value("timestamp_ms", (int64_t)0);
        ev.retries = item.value("retries", 0);
        events_.push_back(std::move(ev));
    }
}

void ChangeQueue::save() const {
    std::lock_guard<std::mutex> lock(mutex_);
    nlohmann::json j = nlohmann::json::array();
    for (auto& ev : events_) {
        nlohmann::json item;
        item["type"] = type_to_string(ev.type);
        item["local_path"] = ev.local_path;
        item["remote_path"] = ev.remote_path;
        item["timestamp_ms"] = ev.timestamp_ms;
        item["retries"] = ev.retries;
        j.push_back(item);
    }

    dfs::utils::ensure_directory(dfs::utils::parent_path(path_));
    std::ofstream f(path_);
    if (f.is_open()) {
        f << j.dump(2);
    }
}

}  // namespace sync
}  // namespace sentinelfs
