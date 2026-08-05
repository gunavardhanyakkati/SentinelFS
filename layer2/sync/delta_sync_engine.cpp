#include "sync/delta_sync_engine.h"
#include "common/crypto_helper.h"
#include "sync/chunk_hasher.h"
#include "common/utils.h"

#include <grpcpp/grpcpp.h>
#include "master.grpc.pb.h"
#include "chunk.grpc.pb.h"

#include <algorithm>
#include <fstream>
#include <spdlog/spdlog.h>

namespace sentinelfs {
namespace sync {

DeltaSyncEngine::DeltaSyncEngine(SyncConfig config, SyncStateStore& state,
                                 BandwidthTracker& bandwidth)
    : config_(std::move(config)), state_(state), bandwidth_(bandwidth)
    , cache_(config_.cache_dir, config_.cache_size_bytes) {
    dfs::ClientConfig client_cfg;
    client_cfg.master_address = config_.master_address;
    client_cfg.chunk_size_bytes = config_.chunk_size_bytes;
    client_cfg.timeout_ms = config_.timeout_ms;
    client_cfg.tenant_root_key_hex = config_.tenant_root_key_hex;
    client_cfg.client_owner = config_.client_owner;
    client_cfg.client_id = config_.client_id;
    client_ = std::make_unique<dfs::client::DFSClient>(client_cfg);

    // Register cache & decompression callbacks on client library
    client_->set_decompress_callback([](const std::string& in, std::string& out) {
        return compression::ZstdCompressor::decompress(in, out);
    });

    client_->set_cache_callbacks(
        [this](const std::string& cid, std::string& data) {
            return cache_.get(cid, data);
        },
        [this](const std::string& cid, const std::string& data) {
            cache_.put(cid, data);
        }
    );
}

bool DeltaSyncEngine::is_online() const {
    std::vector<dfs::client::DFSClient::FileInfo> entries;
    return client_->list_directory("/", entries);
}

std::string DeltaSyncEngine::local_to_remote(const std::string& local_path) const {
    std::string watch = config_.watch_directory;
    if (!watch.empty() && watch.back() == '/') {
        watch.pop_back();
    }

    std::string rel = local_path;
    if (rel.compare(0, watch.size(), watch) == 0) {
        rel = rel.substr(watch.size());
    }
    if (rel.empty() || rel[0] != '/') {
        rel = "/" + rel;
    }

    std::string prefix = dfs::utils::normalize_path(config_.remote_prefix);
    if (prefix == "/") {
        return dfs::utils::normalize_path(rel);
    }
    if (rel == "/") return prefix;
    return dfs::utils::normalize_path(prefix + rel);
}

std::vector<DeltaSyncEngine::ChunkView> DeltaSyncEngine::chunk_file(const std::string& data) const {
    std::vector<ChunkView> chunks;
    int64_t chunk_size = config_.chunk_size_bytes;
    int64_t total = static_cast<int64_t>(data.size());
    int64_t num = total == 0 ? 1 : (total + chunk_size - 1) / chunk_size;

    for (int64_t i = 0; i < num; ++i) {
        ChunkView cv;
        cv.index = i;
        int64_t offset = i * chunk_size;
        int64_t len = std::min(chunk_size, total - offset);
        if (total == 0) {
            cv.data = "";
        } else {
            cv.data = data.substr(static_cast<size_t>(offset), static_cast<size_t>(len));
        }
        cv.hash = sha256_hex(cv.data);
        chunks.push_back(std::move(cv));
    }
    return chunks;
}

bool DeltaSyncEngine::ensure_remote_parents(const std::string& remote_path) {
    std::string norm = dfs::utils::normalize_path(remote_path);
    if (norm == "/") return true;

    std::string parent = dfs::utils::parent_path(norm);
    if (parent != "/" && parent != norm) {
        if (!ensure_remote_parents(parent)) return false;
    }

    dfs::client::DFSClient::FileInfo info;
    if (client_->get_file_info(parent, info)) {
        return info.is_directory;
    }
    return client_->mkdir(parent);
}

bool DeltaSyncEngine::upload_chunk(const std::string& remote_path, const ChunkView& chunk, bool& out_deduped) {
    out_deduped = false;
    // Uses master + chunk gRPC via DFSClient internals pattern.
    dfs::ClientConfig cfg;
    cfg.master_address = config_.master_address;
    cfg.chunk_size_bytes = config_.chunk_size_bytes;
    cfg.timeout_ms = config_.timeout_ms;

    // 1. Prepare raw or compressed payload
    std::string payload = chunk.data;
    if (config_.enable_compression) {
        std::string compressed;
        if (compression::ZstdCompressor::compress(chunk.data, compressed)) {
            payload = std::move(compressed);
            spdlog::debug("[compress] Compressed chunk {} of {} from {} to {} bytes",
                          chunk.index, remote_path, chunk.data.size(), payload.size());
        } else {
            spdlog::error("[compress] Failed to compress chunk {} of {}; sending raw data",
                          chunk.index, remote_path);
        }
    }

    // 2. Convergent Encryption
    std::string key = dfs::crypto::derive_convergent_key(chunk.data);
    std::string iv = dfs::crypto::derive_convergent_iv(key, "chunk-iv-salt");
    std::string ciphertext, tag;
    if (!dfs::crypto::aes_gcm_encrypt(payload, key, iv, ciphertext, tag)) {
        spdlog::error("Convergent encryption failed for {} chunk {}", remote_path, chunk.index);
        return false;
    }
    std::string stored_payload = iv + tag + ciphertext;
    std::string storage_address = sha256_hex(stored_payload);

    // 3. Key Wrapping
    std::string tenant_key = dfs::crypto::from_hex(config_.tenant_root_key_hex);
    std::string wrapped_key_bin;
    if (!dfs::crypto::wrap_key(key, tenant_key, wrapped_key_bin)) {
        spdlog::error("Key wrap failed for {} chunk {}", remote_path, chunk.index);
        return false;
    }
    std::string wrapped_key_hex = dfs::crypto::to_hex(wrapped_key_bin);

    auto channel = grpc::CreateChannel(cfg.master_address, grpc::InsecureChannelCredentials());
    auto master = dfs::master::MasterService::NewStub(channel);

    dfs::master::AllocateChunkRequest alloc_req;
    alloc_req.set_file_path(remote_path);
    alloc_req.set_chunk_index(chunk.index);
    alloc_req.set_chunk_checksum(storage_address);
    alloc_req.set_wrapped_key(wrapped_key_hex);
    alloc_req.set_client_owner(config_.client_owner);

    dfs::master::AllocateChunkResponse alloc_resp;
    grpc::ClientContext alloc_ctx;
    alloc_ctx.set_deadline(std::chrono::system_clock::now() +
                           std::chrono::milliseconds(cfg.timeout_ms));

    auto alloc_status = master->AllocateChunk(&alloc_ctx, alloc_req, &alloc_resp);
    if (!alloc_status.ok() || alloc_resp.status().code() != 0 ||
        alloc_resp.locations_size() == 0) {
        spdlog::error("AllocateChunk failed for {} chunk {}", remote_path, chunk.index);
        return false;
    }

    if (alloc_resp.already_exists()) {
        spdlog::info("[dedup] Chunk {} (hash={}) for {} already exists on cluster; bypassing write",
                     chunk.index, storage_address.substr(0, 8), remote_path);
        out_deduped = true;
    } else {
        std::string primary = alloc_resp.locations(0).address();
        auto chunk_channel = grpc::CreateChannel(primary, grpc::InsecureChannelCredentials());
        auto chunk_stub = dfs::chunk::ChunkService::NewStub(chunk_channel);

        dfs::chunk::WriteChunkRequest write_req;
        write_req.mutable_handle()->set_chunk_id(alloc_resp.handle().chunk_id());
        write_req.set_offset(0);
        write_req.set_data(stored_payload);
        write_req.set_version(alloc_resp.version());
        for (int j = 1; j < alloc_resp.locations_size(); ++j) {
            auto* fwd = write_req.add_forward_to();
            fwd->set_server_id(alloc_resp.locations(j).server_id());
            fwd->set_address(alloc_resp.locations(j).address());
        }

        dfs::chunk::WriteChunkResponse write_resp;
        grpc::ClientContext write_ctx;
        write_ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(60));
        auto write_status = chunk_stub->WriteChunk(&write_ctx, write_req, &write_resp);
        if (!write_status.ok() || write_resp.status().code() != 0) {
            spdlog::error("WriteChunk failed for {} chunk {}", remote_path, chunk.index);
            return false;
        }
    }

    dfs::master::ReportCompletedWriteRequest report_req;
    report_req.set_file_path(remote_path);
    report_req.set_chunk_index(chunk.index);
    report_req.mutable_handle()->set_chunk_id(alloc_resp.handle().chunk_id());
    report_req.set_bytes_written(static_cast<int64_t>(chunk.data.size()));
    report_req.set_chunk_checksum(storage_address);

    dfs::master::ReportCompletedWriteResponse report_resp;
    grpc::ClientContext report_ctx;
    report_ctx.set_deadline(std::chrono::system_clock::now() +
                            std::chrono::milliseconds(cfg.timeout_ms));
    master->ReportCompletedWrite(&report_ctx, report_req, &report_resp);
    return report_resp.status().code() == 0;
}

SyncResult DeltaSyncEngine::sync_upsert(const std::string& local_path,
                                        const std::string& remote_path) {
    SyncResult result;
    std::string norm_remote = dfs::utils::normalize_path(remote_path);

    std::ifstream in(local_path, std::ios::binary);
    if (!in.is_open()) {
        result.error = "cannot open local file";
        return result;
    }
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();

    std::string local_checksum = sha256_hex(data);
    auto chunks = chunk_file(data);
    result.chunks_total = static_cast<int>(chunks.size());

    // ──────────────────────────────────────────────
    // Conflict Detection
    // ──────────────────────────────────────────────
    dfs::client::DFSClient::FileInfo remote_info;
    bool remote_exists = client_->get_file_info(norm_remote, remote_info);
    FileSyncState previous = state_.get(norm_remote);

    bool has_conflict = false;
    if (remote_exists) {
        if (previous.file_version > 0) {
            if (remote_info.file_version > previous.file_version && remote_info.checksum != previous.checksum) {
                has_conflict = true;
            }
        } else {
            // First time syncing this path locally, but remote exists and checksums differ
            if (remote_info.checksum != local_checksum) {
                has_conflict = true;
            }
        }
    }

    if (has_conflict) {
        // Resolve conflict: rename local to conflict copy, download remote
        size_t last_dot = local_path.find_last_of('.');
        size_t last_slash = local_path.find_last_of('/');
        std::string conflict_path;
        int64_t timestamp = dfs::utils::now_sec();
        if (last_dot != std::string::npos && (last_slash == std::string::npos || last_dot > last_slash)) {
            conflict_path = local_path.substr(0, last_dot) + ".conflict." + std::to_string(timestamp) + local_path.substr(last_dot);
        } else {
            conflict_path = local_path + ".conflict." + std::to_string(timestamp);
        }

        std::rename(local_path.c_str(), conflict_path.c_str());
        spdlog::warn("Conflict detected for {}. Renamed local copy to {}", local_path, conflict_path);

        std::string remote_data;
        if (client_->read_file(norm_remote, remote_data)) {
            std::ofstream out(local_path, std::ios::binary);
            if (out.is_open()) {
                out << remote_data;
                out.close();
                spdlog::info("Downloaded latest remote state to {}", local_path);
            }
        }

        // Reset sync state for original path to match newly downloaded content
        auto remote_chunks = chunk_file(remote_data);
        FileSyncState restored_state;
        restored_state.file_size = static_cast<int64_t>(remote_data.size());
        restored_state.file_version = remote_info.file_version;
        restored_state.checksum = remote_info.checksum;
        for (const auto& c : remote_chunks) {
            restored_state.chunk_hashes.push_back(c.hash);
        }
        state_.put(norm_remote, restored_state);
        state_.save();

        result.success = true;
        result.used_delta = false;
        return result;
    }

    std::vector<int64_t> changed_indices;
    for (auto& chunk : chunks) {
        if (static_cast<size_t>(chunk.index) >= previous.chunk_hashes.size() ||
            previous.chunk_hashes[static_cast<size_t>(chunk.index)] != chunk.hash) {
            changed_indices.push_back(chunk.index);
        }
    }

    if (changed_indices.empty()) {
        result.success = true;
        spdlog::debug("No changes for {} — skipping upload", norm_remote);
        return result;
    }

    if (!ensure_remote_parents(norm_remote)) {
        result.error = "failed to create remote parent directories";
        return result;
    }

    if (!remote_exists) {
        if (!client_->create_file(norm_remote)) {
            result.error = "failed to create remote file metadata";
            return result;
        }
    }

    int64_t bytes_uploaded = 0;
    int64_t bytes_deduplicated = 0;
    int chunks_deduplicated = 0;

    for (int64_t idx : changed_indices) {
        auto& chunk = chunks[static_cast<size_t>(idx)];
        bool is_deduped = false;
        if (!upload_chunk(norm_remote, chunk, is_deduped)) {
            result.error = "chunk upload failed at index " + std::to_string(idx);
            return result;
        }
        if (is_deduped) {
            bytes_deduplicated += static_cast<int64_t>(chunk.data.size());
            chunks_deduplicated++;
        } else {
            bytes_uploaded += static_cast<int64_t>(chunk.data.size());
        }
    }

    result.chunks_uploaded = static_cast<int>(changed_indices.size()) - chunks_deduplicated;
    result.chunks_deduplicated = chunks_deduplicated;
    result.bytes_uploaded = bytes_uploaded;
    result.bytes_deduplicated = bytes_deduplicated;
    result.used_delta = !previous.chunk_hashes.empty() &&
                        (result.chunks_uploaded + result.chunks_deduplicated) < result.chunks_total;

    FileSyncState new_state;
    new_state.file_size = static_cast<int64_t>(data.size());
    new_state.chunk_hashes.reserve(chunks.size());
    for (auto& c : chunks) {
        new_state.chunk_hashes.push_back(c.hash);
    }

    // Refresh version and checksum from remote metadata
    dfs::client::DFSClient::FileInfo final_remote_info;
    if (client_->get_file_info(norm_remote, final_remote_info)) {
        new_state.file_version = final_remote_info.file_version;
        new_state.checksum = final_remote_info.checksum;
    }
    state_.put(norm_remote, new_state);
    state_.save();

    result.success = true;

    if (result.used_delta) {
        bandwidth_.record_delta_sync(bytes_uploaded, result.chunks_uploaded, result.chunks_total);
    } else {
        bandwidth_.record_full_sync(bytes_uploaded);
    }

    if (chunks_deduplicated > 0) {
        spdlog::info("[dedup] Synced {} -> {} (uploaded {}/{} chunks, deduped {} chunks, saved {} bytes)",
                     local_path, norm_remote, result.chunks_uploaded, result.chunks_total,
                     chunks_deduplicated, bytes_deduplicated);
    } else {
        spdlog::info("Synced {} -> {} ({}/{} chunks, {} bytes, delta={})",
                     local_path, norm_remote, result.chunks_uploaded, result.chunks_total,
                     bytes_uploaded, result.used_delta);
    }
    return result;
}

bool DeltaSyncEngine::sync_delete(const std::string& remote_path) {
    std::string norm = dfs::utils::normalize_path(remote_path);
    if (!client_->delete_file(norm)) {
        return false;
    }
    state_.remove(norm);
    state_.save();
    spdlog::info("Deleted remote file {}", norm);
    return true;
}

}  // namespace sync
}  // namespace sentinelfs
