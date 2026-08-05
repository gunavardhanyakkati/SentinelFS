#include "master/chunk_manager.h"

#include <algorithm>
#include <spdlog/spdlog.h>
#include <nlohmann/json.hpp>
#include "common/utils.h"

namespace dfs {
namespace master {

ChunkManager::ChunkManager(int replication_factor)
    : replication_factor_(replication_factor) {}

void ChunkManager::register_chunk_server(const std::string& server_id,
                                         const std::string& address) {
    std::unique_lock<std::shared_mutex> lock(servers_mutex_);
    if (servers_.count(server_id)) {
        servers_[server_id].address = address;
        servers_[server_id].alive = true;
        servers_[server_id].last_heartbeat = std::chrono::steady_clock::now();
        return;
    }

    ChunkServerInfo info;
    info.server_id = server_id;
    info.address = address;
    info.last_heartbeat = std::chrono::steady_clock::now();
    info.alive = true;
    servers_[server_id] = std::move(info);

    spdlog::info("Registered chunk server: {} at {}", server_id, address);
}

void ChunkManager::handle_heartbeat(const std::string& server_id,
                                    int64_t available_space,
                                    int32_t num_chunks,
                                    const std::vector<std::string>& chunk_ids) {
    std::unique_lock<std::shared_mutex> lock(servers_mutex_);
    auto it = servers_.find(server_id);
    if (it == servers_.end()) return;

    it->second.available_space = available_space;
    it->second.num_chunks = num_chunks;
    it->second.last_heartbeat = std::chrono::steady_clock::now();
    it->second.alive = true;
    it->second.chunk_ids.clear();
    it->second.chunk_ids.insert(chunk_ids.begin(), chunk_ids.end());

    // Update chunk locations from heartbeat
    lock.unlock();
    std::unique_lock<std::shared_mutex> clock(chunks_mutex_);
    for (auto& cid : chunk_ids) {
        chunks_[cid].chunk_id = cid;
        chunks_[cid].server_ids.insert(server_id);
    }
}

void ChunkManager::check_dead_servers(int timeout_ms) {
    std::unique_lock<std::shared_mutex> lock(servers_mutex_);
    auto now = std::chrono::steady_clock::now();

    for (auto& [sid, info] : servers_) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - info.last_heartbeat).count();
        if (elapsed > timeout_ms && info.alive) {
            info.alive = false;
            spdlog::warn("Chunk server {} declared dead (no heartbeat for {}ms)",
                         sid, elapsed);
        }
    }
}

std::vector<std::string> ChunkManager::get_live_servers() const {
    std::shared_lock<std::shared_mutex> lock(servers_mutex_);
    std::vector<std::string> result;
    for (auto& [sid, info] : servers_) {
        if (info.alive) {
            result.push_back(sid);
        }
    }
    return result;
}

ChunkManager::AllocationResult ChunkManager::allocate_chunk() {
    AllocationResult result;
    result.chunk_id = utils::generate_uuid();
    result.version = 1;

    // Pick servers with most available space
    std::shared_lock<std::shared_mutex> lock(servers_mutex_);

    std::vector<const ChunkServerInfo*> candidates;
    for (auto& [sid, info] : servers_) {
        if (info.alive) {
            candidates.push_back(&info);
        }
    }

    // Sort by available space (descending)
    std::sort(candidates.begin(), candidates.end(),
        [](const ChunkServerInfo* a, const ChunkServerInfo* b) {
            return a->available_space > b->available_space;
        });

    int count = std::min(replication_factor_, static_cast<int>(candidates.size()));
    for (int i = 0; i < count; ++i) {
        result.locations.emplace_back(candidates[i]->server_id, candidates[i]->address);
    }

    lock.unlock();

    // Register chunk metadata
    if (!result.locations.empty()) {
        std::unique_lock<std::shared_mutex> clock(chunks_mutex_);
        ChunkMetadata meta;
        meta.chunk_id = result.chunk_id;
        meta.version = result.version;
        for (auto& [sid, addr] : result.locations) {
            meta.server_ids.insert(sid);
        }
        chunks_[result.chunk_id] = std::move(meta);
    }

    spdlog::debug("Allocated chunk {} with {} replicas", result.chunk_id, result.locations.size());
    return result;
}

std::vector<std::pair<std::string, std::string>>
ChunkManager::get_chunk_locations(const std::string& chunk_id) const {
    std::vector<std::pair<std::string, std::string>> result;

    std::shared_lock<std::shared_mutex> clock(chunks_mutex_);
    auto it = chunks_.find(chunk_id);
    if (it == chunks_.end()) return result;

    auto server_ids = it->second.server_ids;
    clock.unlock();

    std::shared_lock<std::shared_mutex> slock(servers_mutex_);
    for (auto& sid : server_ids) {
        auto sit = servers_.find(sid);
        if (sit != servers_.end() && sit->second.alive) {
            result.emplace_back(sid, sit->second.address);
        }
    }
    return result;
}

int64_t ChunkManager::get_chunk_version(const std::string& chunk_id) const {
    std::shared_lock<std::shared_mutex> lock(chunks_mutex_);
    auto it = chunks_.find(chunk_id);
    if (it == chunks_.end()) return 0;
    return it->second.version;
}

void ChunkManager::add_chunk_location(const std::string& chunk_id,
                                      const std::string& server_id) {
    std::unique_lock<std::shared_mutex> lock(chunks_mutex_);
    chunks_[chunk_id].chunk_id = chunk_id;
    chunks_[chunk_id].server_ids.insert(server_id);
}

void ChunkManager::remove_chunk(const std::string& chunk_id) {
    std::unique_lock<std::shared_mutex> lock(chunks_mutex_);
    chunks_.erase(chunk_id);
}

void ChunkManager::set_chunk_checksum(const std::string& chunk_id, const std::string& checksum) {
    std::unique_lock<std::shared_mutex> lock(chunks_mutex_);
    chunks_[chunk_id].chunk_id = chunk_id;
    chunks_[chunk_id].checksum = checksum;
    if (!checksum.empty()) {
        checksum_to_chunk_id_[checksum] = chunk_id;
    }
}

std::vector<UnderReplicatedChunk> ChunkManager::get_under_replicated_chunks() const {
    std::vector<UnderReplicatedChunk> result;

    std::shared_lock<std::shared_mutex> clock(chunks_mutex_);
    auto chunks_copy = chunks_;
    clock.unlock();

    std::shared_lock<std::shared_mutex> slock(servers_mutex_);
    for (auto& [cid, meta] : chunks_copy) {
        UnderReplicatedChunk ur;
        ur.chunk_id = cid;
        ur.version = meta.version;
        ur.target_replicas = replication_factor_;

        for (auto& sid : meta.server_ids) {
            auto sit = servers_.find(sid);
            if (sit != servers_.end() && sit->second.alive) {
                ur.live_replicas++;
                ur.sources.emplace_back(sid, sit->second.address);
            }
        }

        if (ur.live_replicas > 0 && ur.live_replicas < ur.target_replicas) {
            result.push_back(std::move(ur));
        }
    }
    return result;
}

std::optional<std::pair<std::string, std::string>>
ChunkManager::pick_replica_target(const std::string& chunk_id) const {
    std::shared_lock<std::shared_mutex> clock(chunks_mutex_);
    auto cit = chunks_.find(chunk_id);
    if (cit == chunks_.end()) return std::nullopt;
    auto existing = cit->second.server_ids;
    clock.unlock();

    std::shared_lock<std::shared_mutex> slock(servers_mutex_);
    const ChunkServerInfo* best = nullptr;
    for (auto& [sid, info] : servers_) {
        if (!info.alive) continue;
        if (existing.count(sid)) continue;
        if (!best || info.available_space > best->available_space) {
            best = &info;
        }
    }
    if (!best) return std::nullopt;
    return std::make_pair(best->server_id, best->address);
}

int ChunkManager::count_live_servers() const {
    std::shared_lock<std::shared_mutex> lock(servers_mutex_);
    int n = 0;
    for (auto& [sid, info] : servers_) {
        if (info.alive) ++n;
    }
    return n;
}

int ChunkManager::count_total_servers() const {
    std::shared_lock<std::shared_mutex> lock(servers_mutex_);
    return static_cast<int>(servers_.size());
}

int ChunkManager::count_chunks() const {
    std::shared_lock<std::shared_mutex> lock(chunks_mutex_);
    return static_cast<int>(chunks_.size());
}

int ChunkManager::count_under_replicated() const {
    return static_cast<int>(get_under_replicated_chunks().size());
}

std::string ChunkManager::serialize_chunk_meta() const {
    nlohmann::json j = nlohmann::json::array();
    std::shared_lock<std::shared_mutex> lock(chunks_mutex_);
    for (auto& [cid, meta] : chunks_) {
        nlohmann::json je;
        je["chunk_id"] = meta.chunk_id;
        je["version"] = meta.version;
        je["checksum"] = meta.checksum;
        je["dedup_ref_count"] = meta.dedup_ref_count;
        je["compression_enabled"] = meta.compression_enabled;
        je["server_ids"] = nlohmann::json::array();
        for (auto& s : meta.server_ids) {
            je["server_ids"].push_back(s);
        }
        j.push_back(je);
    }
    return j.dump();
}

void ChunkManager::deserialize_chunk_meta(const std::string& data) {
    auto j = nlohmann::json::parse(data);
    std::unique_lock<std::shared_mutex> lock(chunks_mutex_);
    checksum_to_chunk_id_.clear();
    for (auto& je : j) {
        ChunkMetadata meta;
        meta.chunk_id = je.value("chunk_id", "");
        meta.version = je.value("version", (int64_t)1);
        meta.checksum = je.value("checksum", "");
        meta.dedup_ref_count = je.value("dedup_ref_count", 1);
        meta.compression_enabled = je.value("compression_enabled", false);
        for (auto& s : je["server_ids"]) {
            meta.server_ids.insert(s.get<std::string>());
        }
        if (!meta.checksum.empty()) {
            checksum_to_chunk_id_[meta.checksum] = meta.chunk_id;
        }
        chunks_[meta.chunk_id] = std::move(meta);
    }
}

std::string ChunkManager::get_chunk_by_checksum(const std::string& checksum) const {
    std::shared_lock<std::shared_mutex> lock(chunks_mutex_);
    auto it = checksum_to_chunk_id_.find(checksum);
    if (it != checksum_to_chunk_id_.end()) {
        return it->second;
    }
    return "";
}

void ChunkManager::increment_ref(const std::string& chunk_id) {
    std::unique_lock<std::shared_mutex> lock(chunks_mutex_);
    auto it = chunks_.find(chunk_id);
    if (it != chunks_.end()) {
        it->second.dedup_ref_count++;
        spdlog::debug("Incremented ref for chunk {}, new ref count: {}", chunk_id, it->second.dedup_ref_count);
    }
}

void ChunkManager::decrement_ref(const std::string& chunk_id) {
    std::unique_lock<std::shared_mutex> lock(chunks_mutex_);
    auto it = chunks_.find(chunk_id);
    if (it != chunks_.end()) {
        it->second.dedup_ref_count--;
        spdlog::debug("Decremented ref for chunk {}, new ref count: {}", chunk_id, it->second.dedup_ref_count);
        if (it->second.dedup_ref_count <= 0) {
            std::string checksum = it->second.checksum;
            if (!checksum.empty()) {
                checksum_to_chunk_id_.erase(checksum);
            }
            {
                std::lock_guard<std::mutex> rlock(retired_mutex_);
                retired_chunks_.insert(chunk_id);
            }
            spdlog::info("Retired chunk {} (ref count hit 0)", chunk_id);
            chunks_.erase(it);
        }
    }
}

std::vector<std::string> ChunkManager::get_chunks_to_delete_for_server(
    const std::string& server_id, const std::vector<std::string>& reported_chunks) {
    std::lock_guard<std::mutex> lock(retired_mutex_);
    std::vector<std::string> to_delete;
    for (const auto& cid : reported_chunks) {
        if (retired_chunks_.count(cid)) {
            to_delete.push_back(cid);
        }
    }
    return to_delete;
}

}  // namespace master
}  // namespace dfs
