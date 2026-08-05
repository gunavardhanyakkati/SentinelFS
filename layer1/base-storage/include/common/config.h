#pragma once

#include <string>
#include <vector>
#include <cstdint>
#include <nlohmann/json.hpp>

namespace dfs {

struct PeerConfig {
    std::string id;
    std::string address;  // host:port
};

struct MasterConfig {
    std::string id;
    std::string address;
    std::string raft_address;
    std::vector<PeerConfig> peers;
    int replication_factor = 3;
    int64_t chunk_size_bytes = 8 * 1024 * 1024;  // 8 MB default (SentinelFS M1)
    int heartbeat_interval_ms = 5000;
    std::string data_dir = "/tmp/dfs/master";
    int metrics_port = 9090;  // Prometheus /metrics (SentinelFS M1)
    int version_retention_limit = 10; // SentinelFS M3
};

struct ChunkServerConfig {
    std::string id;
    std::string address;
    std::string master_address;
    std::string data_dir = "/tmp/dfs/chunk";
    int64_t max_storage_bytes = 10LL * 1024 * 1024 * 1024;  // 10 GB
    int heartbeat_interval_ms = 3000;
    int metrics_port = 9091;  // Prometheus /metrics (SentinelFS M1)
};

struct ClientConfig {
    std::string master_address;
    int64_t chunk_size_bytes = 8 * 1024 * 1024;
    int max_retries = 3;
    int timeout_ms = 5000;
    std::string tenant_root_key_hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    std::string client_owner = "system";
    std::string client_id = "client-default";
};

MasterConfig load_master_config(const std::string& path);
ChunkServerConfig load_chunk_config(const std::string& path);
ClientConfig load_client_config(const std::string& path);

}  // namespace dfs
