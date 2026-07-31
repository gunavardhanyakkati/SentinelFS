#pragma once

#include <string>
#include <list>
#include <map>
#include <mutex>
#include <cstdint>

namespace sentinelfs {
namespace cache {

class LRUCache {
public:
    LRUCache(std::string cache_dir, int64_t max_size_bytes);
    ~LRUCache() = default;

    // Retrieve chunk from cache. Bumps chunk to MRU.
    bool get(const std::string& chunk_id, std::string& out_data);

    // Save chunk to cache. Evicts LRU chunks if size exceeds max_size_bytes.
    void put(const std::string& chunk_id, const std::string& data);

    // Hit-rate metrics
    int64_t hits() const;
    int64_t misses() const;
    double hit_rate() const;

private:
    std::string chunk_path(const std::string& chunk_id) const;
    void load_existing_cache();
    void evict_if_needed();

    std::string cache_dir_;
    int64_t max_size_bytes_;
    int64_t current_size_bytes_ = 0;

    mutable std::mutex mutex_;
    
    // MRU at front, LRU at back
    std::list<std::string> lru_list_;
    
    // chunk_id -> {chunk_size_bytes, iterator in lru_list_}
    std::map<std::string, std::pair<int64_t, std::list<std::string>::iterator>> cache_map_;

    int64_t hits_ = 0;
    int64_t misses_ = 0;
};

}  // namespace cache
}  // namespace sentinelfs
