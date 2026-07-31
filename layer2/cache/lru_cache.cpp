#include "cache/lru_cache.h"

#include <filesystem>
#include <fstream>
#include <algorithm>
#include <vector>
#include <spdlog/spdlog.h>

namespace fs = std::filesystem;

namespace sentinelfs {
namespace cache {

LRUCache::LRUCache(std::string cache_dir, int64_t max_size_bytes)
    : cache_dir_(std::move(cache_dir))
    , max_size_bytes_(max_size_bytes)
{
    load_existing_cache();
}

std::string LRUCache::chunk_path(const std::string& chunk_id) const {
    return (fs::path(cache_dir_) / chunk_id).string();
}

void LRUCache::load_existing_cache() {
    std::lock_guard<std::mutex> lock(mutex_);
    lru_list_.clear();
    cache_map_.clear();
    current_size_bytes_ = 0;

    try {
        if (!fs::exists(cache_dir_)) {
            fs::create_directories(cache_dir_);
            return;
        }

        struct CacheEntry {
            std::string chunk_id;
            int64_t size;
            fs::file_time_type last_write;
        };
        std::vector<CacheEntry> entries;

        for (const auto& entry : fs::directory_iterator(cache_dir_)) {
            if (entry.is_regular_file()) {
                CacheEntry ce;
                ce.chunk_id = entry.path().filename().string();
                ce.size = static_cast<int64_t>(entry.file_size());
                ce.last_write = entry.last_write_time();
                entries.push_back(ce);
            }
        }

        // Sort ascending by modification time (oldest first)
        std::sort(entries.begin(), entries.end(), [](const CacheEntry& a, const CacheEntry& b) {
            return a.last_write < b.last_write;
        });

        for (const auto& ce : entries) {
            lru_list_.push_front(ce.chunk_id); // MRU goes to front
            cache_map_[ce.chunk_id] = {ce.size, lru_list_.begin()};
            current_size_bytes_ += ce.size;
        }

        spdlog::info("[cache] Loaded {} chunks from disk, total cache size: {}/{} bytes",
                     cache_map_.size(), current_size_bytes_, max_size_bytes_);

    } catch (const std::exception& ex) {
        spdlog::error("[cache] Failed to load existing cache from directory {}: {}", cache_dir_, ex.what());
    }
}

bool LRUCache::get(const std::string& chunk_id, std::string& out_data) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = cache_map_.find(chunk_id);
    if (it == cache_map_.end()) {
        misses_++;
        return false;
    }

    std::string path = chunk_path(chunk_id);
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        // Cache file deleted or corrupt
        lru_list_.erase(it->second.second);
        current_size_bytes_ -= it->second.first;
        cache_map_.erase(it);
        misses_++;
        return false;
    }

    out_data.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();

    // Bump to front (MRU)
    lru_list_.erase(it->second.second);
    lru_list_.push_front(chunk_id);
    it->second.second = lru_list_.begin();

    // Refresh last write time to reflect access
    try {
        fs::last_write_time(path, fs::file_time_type::clock::now());
    } catch (...) {}

    hits_++;
    return true;
}

void LRUCache::put(const std::string& chunk_id, const std::string& data) {
    std::lock_guard<std::mutex> lock(mutex_);

    // Remove if already exists to overwrite
    auto it = cache_map_.find(chunk_id);
    if (it != cache_map_.end()) {
        current_size_bytes_ -= it->second.first;
        lru_list_.erase(it->second.second);
        cache_map_.erase(it);
    }

    std::string path = chunk_path(chunk_id);
    std::ofstream out(path, std::ios::binary);
    if (!out.is_open()) {
        spdlog::error("[cache] Failed to open cache file for writing: {}", path);
        return;
    }
    out.write(data.data(), data.size());
    out.close();

    int64_t chunk_size = static_cast<int64_t>(data.size());
    lru_list_.push_front(chunk_id);
    cache_map_[chunk_id] = {chunk_size, lru_list_.begin()};
    current_size_bytes_ += chunk_size;

    evict_if_needed();
}

void LRUCache::evict_if_needed() {
    while (current_size_bytes_ > max_size_bytes_ && !lru_list_.empty()) {
        std::string lru_chunk = lru_list_.back();
        auto it = cache_map_.find(lru_chunk);
        if (it != cache_map_.end()) {
            current_size_bytes_ -= it->second.first;
            std::string path = chunk_path(lru_chunk);
            try {
                fs::remove(path);
                spdlog::info("[cache] Evicted chunk {} from cache", lru_chunk);
            } catch (...) {}
            cache_map_.erase(it);
        }
        lru_list_.pop_back();
    }
}

int64_t LRUCache::hits() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return hits_;
}

int64_t LRUCache::misses() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return misses_;
}

double LRUCache::hit_rate() const {
    std::lock_guard<std::mutex> lock(mutex_);
    int64_t total = hits_ + misses_;
    if (total == 0) return 0.0;
    return static_cast<double>(hits_) / total;
}

}  // namespace cache
}  // namespace sentinelfs
