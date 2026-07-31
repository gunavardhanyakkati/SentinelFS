#include "sentinelfs/replication_manager.h"

#include "chunk.grpc.pb.h"

#include <grpcpp/grpcpp.h>
#include <spdlog/spdlog.h>

namespace sentinelfs {

ReplicationManager::ReplicationManager(dfs::master::ChunkManager* chunks, int64_t chunk_size_bytes)
    : chunks_(chunks), chunk_size_bytes_(chunk_size_bytes) {}

void ReplicationManager::start(int interval_ms) {
    if (running_.exchange(true)) return;
    thread_ = std::thread(&ReplicationManager::loop, this, interval_ms);
    spdlog::info("ReplicationManager started (interval={}ms)", interval_ms);
}

void ReplicationManager::stop() {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
}

void ReplicationManager::loop(int interval_ms) {
    while (running_) {
        std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms));
        if (!running_) break;

        auto under_replicated = chunks_->get_under_replicated_chunks();
        for (auto& chunk : under_replicated) {
            if (!running_) break;

            in_progress_++;
            if (replicate_one(chunk)) {
                completed_++;
                spdlog::info("Re-replicated chunk {} (now targeting {} replicas)",
                             chunk.chunk_id, chunk.target_replicas);
            } else {
                failed_++;
                spdlog::warn("Failed to re-replicate chunk {}", chunk.chunk_id);
            }
            in_progress_--;
        }
    }
}

bool ReplicationManager::replicate_one(const dfs::master::UnderReplicatedChunk& chunk) {
    if (chunk.sources.empty()) return false;

    auto target = chunks_->pick_replica_target(chunk.chunk_id);
    if (!target) return false;

    auto [src_id, src_addr] = chunk.sources.front();
    auto [tgt_id, tgt_addr] = *target;
    (void)src_id;

    auto src_channel = grpc::CreateChannel(src_addr, grpc::InsecureChannelCredentials());
    auto src_stub = dfs::chunk::ChunkService::NewStub(src_channel);

    dfs::chunk::ReadChunkRequest read_req;
    read_req.mutable_handle()->set_chunk_id(chunk.chunk_id);
    read_req.set_offset(0);
    read_req.set_length(chunk_size_bytes_);
    read_req.set_version(chunk.version);

    dfs::chunk::ReadChunkResponse read_resp;
    grpc::ClientContext read_ctx;
    auto read_status = src_stub->ReadChunk(&read_ctx, read_req, &read_resp);
    if (!read_status.ok() || read_resp.status().code() != 0) {
        spdlog::warn("ReadChunk failed for {} from {}: {}",
                     chunk.chunk_id, src_addr, read_status.error_message());
        return false;
    }

    auto tgt_channel = grpc::CreateChannel(tgt_addr, grpc::InsecureChannelCredentials());
    auto tgt_stub = dfs::chunk::ChunkService::NewStub(tgt_channel);

    dfs::chunk::ReplicateChunkRequest rep_req;
    rep_req.mutable_handle()->set_chunk_id(chunk.chunk_id);
    rep_req.set_data(read_resp.data());
    rep_req.set_version(chunk.version);

    dfs::chunk::ReplicateChunkResponse rep_resp;
    grpc::ClientContext rep_ctx;
    auto rep_status = tgt_stub->ReplicateChunk(&rep_ctx, rep_req, &rep_resp);
    if (!rep_status.ok() || rep_resp.status().code() != 0) {
        spdlog::warn("ReplicateChunk failed for {} to {}: {}",
                     chunk.chunk_id, tgt_addr, rep_status.error_message());
        return false;
    }

    chunks_->add_chunk_location(chunk.chunk_id, tgt_id);
    return true;
}

}  // namespace sentinelfs
