#include "master/master_server.h"

#include <spdlog/spdlog.h>
#include <nlohmann/json.hpp>
#include "common/utils.h"

namespace dfs {
namespace master {

// ──────────────────────────────────────────────
// MasterStateMachine
// ──────────────────────────────────────────────

MasterStateMachine::MasterStateMachine(MetadataManager* meta, ChunkManager* chunk_mgr,
                                       int64_t chunk_size_bytes, int version_retention_limit)
    : meta_(meta), chunk_mgr_(chunk_mgr), chunk_size_bytes_(chunk_size_bytes)
    , version_retention_limit_(version_retention_limit) {}

void MasterStateMachine::apply(const std::string& command_type, const std::string& data) {
    try {
        auto j = nlohmann::json::parse(data);

        if (command_type == "create_file") {
            std::string owner = j.value("owner", "system");
            std::string permissions = j.value("permissions", "rw-r--r--");
            meta_->create_file(j["path"].get<std::string>(), owner, permissions);
        }
        else if (command_type == "delete_file") {
            std::vector<std::string> dereferenced;
            meta_->delete_file(j["path"].get<std::string>(), &dereferenced);
            for (const auto& cid : dereferenced) {
                chunk_mgr_->decrement_ref(cid);
            }
        }
        else if (command_type == "mkdir") {
            meta_->mkdir(j["path"].get<std::string>());
        }
        else if (command_type == "assign_chunk") {
            std::string path = j["path"].get<std::string>();
            int64_t chunk_index = j["chunk_index"].get<int64_t>();
            std::string chunk_id = j["chunk_id"].get<std::string>();
            std::vector<std::string> dereferenced;
            meta_->set_chunk(path, chunk_index, chunk_id, &dereferenced);
            for (const auto& cid : dereferenced) {
                chunk_mgr_->decrement_ref(cid);
            }
            chunk_mgr_->increment_ref(chunk_id);
        }
        else if (command_type == "update_file_size") {
            std::string path = j["path"].get<std::string>();
            int64_t chunk_index = j["chunk_index"].get<int64_t>();
            int64_t bytes_written = j["bytes_written"].get<int64_t>();

            FileEntry entry;
            if (meta_->get_file(path, entry)) {
                int64_t new_size = chunk_index * chunk_size_bytes_ + bytes_written;
                if (new_size > entry.file_size) {
                    meta_->update_file_size(path, new_size);
                }
                std::string checksum = j.value("chunk_checksum", "");
                std::vector<std::string> dereferenced;
                meta_->bump_file_version(path, checksum, version_retention_limit_, &dereferenced);
                for (const auto& cid : dereferenced) {
                    chunk_mgr_->decrement_ref(cid);
                }
                if (!checksum.empty() && j.contains("chunk_id")) {
                    chunk_mgr_->set_chunk_checksum(j["chunk_id"].get<std::string>(), checksum);
                }
            }
        }
        else if (command_type == "restore_file_version") {
            std::string path = j["path"].get<std::string>();
            int64_t version = j["version"].get<int64_t>();
            std::vector<std::string> dereferenced;
            meta_->restore_file_version(path, version, version_retention_limit_, &dereferenced);
            for (const auto& cid : dereferenced) {
                chunk_mgr_->decrement_ref(cid);
            }
        }
        else {
            spdlog::warn("Unknown command type: {}", command_type);
        }
    } catch (const std::exception& ex) {
        spdlog::error("Failed to apply command {}: {}", command_type, ex.what());
    }
}

// ──────────────────────────────────────────────
// MasterServer
// ──────────────────────────────────────────────

MasterServer::MasterServer(const MasterConfig& config)
    : config_(config)
    , chunk_manager_(config.replication_factor)
    , state_machine_(&metadata_, &chunk_manager_, config.chunk_size_bytes, config.version_retention_limit)
{
    utils::ensure_directory(config_.data_dir);

    // Build peer list including self for Raft
    std::vector<PeerConfig> all_peers = config_.peers;

    raft_node_ = std::make_unique<raft::RaftNode>(
        config_.id,
        config_.raft_address,
        all_peers,
        &state_machine_,
        config_.data_dir
    );

    spdlog::info("MasterServer created: id={}, address={}, raft_address={}",
                 config_.id, config_.address, config_.raft_address);
}

MasterServer::~MasterServer() {
    stop();
}

void MasterServer::start() {
    running_ = true;

    // Start Raft node
    raft_node_->start();

    // Start Raft gRPC server
    {
        grpc::ServerBuilder builder;
        builder.AddListeningPort(config_.raft_address, grpc::InsecureServerCredentials());
        raft_service_ = std::make_unique<raft::RaftServiceImpl>(raft_node_.get());
        builder.RegisterService(raft_service_.get());
        raft_grpc_server_ = builder.BuildAndStart();
        spdlog::info("Raft gRPC server listening on {}", config_.raft_address);
    }

    // Start Master gRPC server
    {
        grpc::ServerBuilder builder;
        builder.AddListeningPort(config_.address, grpc::InsecureServerCredentials());
        builder.SetMaxReceiveMessageSize(128 * 1024 * 1024);  // 128MB
        master_service_ = std::make_unique<MasterServiceImpl>(this);
        builder.RegisterService(master_service_.get());
        master_grpc_server_ = builder.BuildAndStart();
        spdlog::info("Master gRPC server listening on {}", config_.address);
    }

    // Start health check thread
    health_thread_ = std::thread(&MasterServer::health_check_loop, this);

    spdlog::info("MasterServer started successfully");
}

void MasterServer::stop() {
    if (!running_.exchange(false)) return;

    // Shut down gRPC servers first to stop accepting new RPCs
    if (master_grpc_server_) master_grpc_server_->Shutdown();
    if (raft_grpc_server_) raft_grpc_server_->Shutdown();

    // Brief delay for any in-flight detached threads to finish
    std::this_thread::sleep_for(std::chrono::milliseconds(300));

    if (raft_node_) raft_node_->stop();
    if (health_thread_.joinable()) health_thread_.join();

    spdlog::info("MasterServer stopped");
}

void MasterServer::wait() {
    if (master_grpc_server_) {
        master_grpc_server_->Wait();
    }
}

void MasterServer::health_check_loop() {
    while (running_) {
        std::this_thread::sleep_for(
            std::chrono::milliseconds(config_.heartbeat_interval_ms));
        if (!running_) break;

        chunk_manager_.check_dead_servers(config_.heartbeat_interval_ms * 5);

        auto live = chunk_manager_.get_live_servers();
        spdlog::debug("Health check: {} live chunk servers", live.size());
    }
}

}  // namespace master
}  // namespace dfs
