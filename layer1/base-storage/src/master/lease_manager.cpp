#include "master/lease_manager.h"
#include <nlohmann/json.hpp>

namespace dfs {
namespace master {

bool LeaseManager::check_conflict(const std::string& path, const std::string& client_id,
                                  dfs::master::LeaseType requested_type, bool& out_should_recall) const {
    out_should_recall = false;
    auto it = leases_.find(path);
    if (it == leases_.end() || it->second.empty()) {
        return false;
    }

    for (const auto& lease : it->second) {
        if (lease.client_id == client_id) {
            if (requested_type == dfs::master::LEASE_EW && lease.lease_type == dfs::master::LEASE_SR && it->second.size() > 1) {
                out_should_recall = true;
                return true;
            }
            continue;
        }

        if (lease.lease_type == dfs::master::LEASE_EW) {
            out_should_recall = true;
            return true;
        }
        if (requested_type == dfs::master::LEASE_EW) {
            out_should_recall = true;
            return true;
        }
    }
    return false;
}

bool LeaseManager::acquire_lease(const std::string& path, const std::string& client_id,
                                 dfs::master::LeaseType lease_type, int64_t expiration_time) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    bool should_recall = false;
    if (check_conflict(path, client_id, lease_type, should_recall)) {
        return false;
    }

    auto& list = leases_[path];
    bool found = false;
    for (auto& lease : list) {
        if (lease.client_id == client_id) {
            lease.lease_type = lease_type;
            lease.expiration_time = expiration_time;
            lease.recalling = false;
            found = true;
            break;
        }
    }
    if (!found) {
        list.push_back({path, client_id, lease_type, expiration_time, false});
    }
    return true;
}

bool LeaseManager::release_lease(const std::string& path, const std::string& client_id,
                                 dfs::master::LeaseType lease_type) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = leases_.find(path);
    if (it == leases_.end()) return false;

    auto& list = it->second;
    for (auto lit = list.begin(); lit != list.end(); ++lit) {
        if (lit->client_id == client_id && lit->lease_type == lease_type) {
            list.erase(lit);
            if (list.empty()) {
                leases_.erase(it);
            }
            return true;
        }
    }
    return false;
}

bool LeaseManager::renew_leases(const std::string& client_id, int64_t expiration_time) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    bool renewed_any = false;
    for (auto& [path, list] : leases_) {
        for (auto& lease : list) {
            if (lease.client_id == client_id) {
                lease.expiration_time = expiration_time;
                renewed_any = true;
            }
        }
    }
    return renewed_any;
}

void LeaseManager::mark_recalling(const std::string& path) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto it = leases_.find(path);
    if (it != leases_.end()) {
        for (auto& lease : it->second) {
            lease.recalling = true;
        }
    }
}

std::vector<Lease> LeaseManager::get_leases_on_path(const std::string& path) const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    auto it = leases_.find(path);
    if (it != leases_.end()) {
        return it->second;
    }
    return {};
}

std::vector<std::string> LeaseManager::get_recalls_for_client(const std::string& client_id) const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    std::vector<std::string> recalled_paths;
    for (const auto& [path, list] : leases_) {
        for (const auto& lease : list) {
            if (lease.client_id == client_id && lease.recalling) {
                recalled_paths.push_back(path);
            }
        }
    }
    return recalled_paths;
}

std::vector<Lease> LeaseManager::get_expired_leases(int64_t current_time) const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    std::vector<Lease> expired;
    for (const auto& [path, list] : leases_) {
        for (const auto& lease : list) {
            if (lease.expiration_time < current_time) {
                expired.push_back(lease);
            }
        }
    }
    return expired;
}

std::string LeaseManager::serialize() const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    nlohmann::json j = nlohmann::json::array();
    for (const auto& [path, list] : leases_) {
        for (const auto& lease : list) {
            nlohmann::json lj;
            lj["path"] = lease.path;
            lj["client_id"] = lease.client_id;
            lj["lease_type"] = static_cast<int>(lease.lease_type);
            lj["expiration_time"] = lease.expiration_time;
            lj["recalling"] = lease.recalling;
            j.push_back(lj);
        }
    }
    return j.dump();
}

void LeaseManager::deserialize(const std::string& data) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    leases_.clear();
    if (data.empty()) return;
    try {
        auto j = nlohmann::json::parse(data);
        for (const auto& lj : j) {
            Lease lease;
            lease.path = lj.value("path", "");
            lease.client_id = lj.value("client_id", "");
            lease.lease_type = static_cast<dfs::master::LeaseType>(lj.value("lease_type", 0));
            lease.expiration_time = lj.value("expiration_time", (int64_t)0);
            lease.recalling = lj.value("recalling", false);
            leases_[lease.path].push_back(lease);
        }
    } catch (...) {}
}

} // namespace master
} // namespace dfs
