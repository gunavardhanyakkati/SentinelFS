#pragma once

#include <string>
#include <vector>
#include <map>
#include <shared_mutex>
#include "master.pb.h"

namespace dfs {
namespace master {

struct Lease {
    std::string path;
    std::string client_id;
    dfs::master::LeaseType lease_type;
    int64_t expiration_time; // Epoch timestamp (seconds)
    bool recalling = false;
};

class LeaseManager {
public:
    LeaseManager() = default;

    // Core lease mutations
    bool acquire_lease(const std::string& path, const std::string& client_id,
                       dfs::master::LeaseType lease_type, int64_t expiration_time);
    bool release_lease(const std::string& path, const std::string& client_id,
                       dfs::master::LeaseType lease_type);
    bool renew_leases(const std::string& client_id, int64_t expiration_time);
    void mark_recalling(const std::string& path);

    // Get current lease states
    std::vector<Lease> get_leases_on_path(const std::string& path) const;
    std::vector<std::string> get_recalls_for_client(const std::string& client_id) const;
    std::vector<Lease> get_expired_leases(int64_t current_time) const;

    // Check conflict without mutating
    bool check_conflict(const std::string& path, const std::string& client_id,
                        dfs::master::LeaseType requested_type, bool& out_should_recall) const;

    // Serialization for state machine snapshots
    std::string serialize() const;
    void deserialize(const std::string& data);

private:
    mutable std::shared_mutex mutex_;
    std::map<std::string, std::vector<Lease>> leases_; // path -> leases
};

} // namespace master
} // namespace dfs
