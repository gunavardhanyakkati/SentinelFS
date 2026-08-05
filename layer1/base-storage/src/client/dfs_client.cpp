#include "client/dfs_client.h"
#include "common/crypto_helper.h"

#include <spdlog/spdlog.h>
#include "common/utils.h"
#include <openssl/sha.h>
#include <zstd.h>
#include <iomanip>
#include <sstream>

namespace {
std::string sha256_hex(const std::string& data) {
    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(data.data()), data.size(), hash);
    std::ostringstream oss;
    for (int i = 0; i < SHA256_DIGEST_LENGTH; ++i) {
        oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(hash[i]);
    }
    return oss.str();
}

bool decompress_zstd(const std::string& input, std::string& output) {
    if (input.empty()) {
        output.clear();
        return true;
    }
    unsigned long long const r_size = ZSTD_getFrameContentSize(input.data(), input.size());
    if (r_size == ZSTD_CONTENTSIZE_ERROR) {
        return false;
    }
    size_t decomp_buf_size = r_size;
    if (r_size == ZSTD_CONTENTSIZE_UNKNOWN) {
        decomp_buf_size = 16 * 1024 * 1024;
    }
    output.resize(decomp_buf_size);
    size_t const d_size = ZSTD_decompress(
        &output[0], decomp_buf_size,
        input.data(), input.size()
    );
    if (ZSTD_isError(d_size)) {
        return false;
    }
    output.resize(d_size);
    return true;
}
}

namespace dfs {
namespace client {

DFSClient::DFSClient(const ClientConfig& config)
    : config_(config)
{
    auto channel = grpc::CreateChannel(config_.master_address,
                                       grpc::InsecureChannelCredentials());
    master_stub_ = dfs::master::MasterService::NewStub(channel);
    spdlog::info("DFSClient connected to master at {}", config_.master_address);

    heartbeat_running_ = true;
    heartbeat_thread_ = std::thread(&DFSClient::heartbeat_loop, this);
}

DFSClient::~DFSClient() {
    if (heartbeat_running_.exchange(false)) {
        if (heartbeat_thread_.joinable()) {
            heartbeat_thread_.join();
        }
    }
    std::vector<HeldLease> leases_to_release;
    {
        std::unique_lock<std::mutex> lock(lease_mutex_);
        for (auto& [path, lease] : held_leases_) {
            leases_to_release.push_back(lease);
        }
        held_leases_.clear();
    }

    for (const auto& lease : leases_to_release) {
        dfs::master::ReleaseLeaseRequest req;
        req.set_path(lease.path);
        req.set_client_id(config_.client_id);
        req.set_lease_type(lease.lease_type);

        dfs::master::ReleaseLeaseResponse resp;
        grpc::ClientContext ctx;
        ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(config_.timeout_ms));
        master_stub_->ReleaseLease(&ctx, req, &resp);
    }
}

bool DFSClient::acquire_lease_client(const std::string& path, dfs::master::LeaseType lease_type) {
    std::string norm_path = utils::normalize_path(path);
    {
        std::unique_lock<std::mutex> lock(lease_mutex_);
        auto it = held_leases_.find(norm_path);
        if (it != held_leases_.end()) {
            if (it->second.lease_type == lease_type || it->second.lease_type == dfs::master::LEASE_EW) {
                return true;
            }
        }
    }

    int64_t timeout_ms = 25000;
    auto start_time = std::chrono::system_clock::now();

    while (true) {
        dfs::master::AcquireLeaseRequest req;
        req.set_path(norm_path);
        req.set_client_id(config_.client_id);
        req.set_lease_type(lease_type);

        dfs::master::AcquireLeaseResponse resp;
        grpc::ClientContext ctx;
        ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(config_.timeout_ms));

        auto status = master_stub_->AcquireLease(&ctx, req, &resp);
        if (status.ok() && resp.status().code() == 0) {
            if (resp.granted()) {
                std::unique_lock<std::mutex> lock(lease_mutex_);
                held_leases_[norm_path] = {norm_path, lease_type, false};
                spdlog::info("[lease-client] Successfully acquired lease of type {} on {}", lease_type, norm_path);
                return true;
            }
        }

        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now() - start_time).count();
        if (elapsed > timeout_ms) {
            spdlog::error("[lease-client] Timeout acquiring lease of type {} on {}", lease_type, norm_path);
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

bool DFSClient::release_lease_client(const std::string& path, dfs::master::LeaseType lease_type) {
    std::string norm_path = utils::normalize_path(path);
    {
        std::unique_lock<std::mutex> lock(lease_mutex_);
        auto it = held_leases_.find(norm_path);
        if (it == held_leases_.end() || it->second.lease_type != lease_type) {
            return false;
        }
        held_leases_.erase(it);
    }

    dfs::master::ReleaseLeaseRequest req;
    req.set_path(norm_path);
    req.set_client_id(config_.client_id);
    req.set_lease_type(lease_type);

    dfs::master::ReleaseLeaseResponse resp;
    grpc::ClientContext ctx;
    ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(config_.timeout_ms));

    auto status = master_stub_->ReleaseLease(&ctx, req, &resp);
    return status.ok() && resp.status().code() == 0;
}

void DFSClient::heartbeat_loop() {
    while (heartbeat_running_) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        if (!heartbeat_running_) break;

        bool has_leases = false;
        {
            std::unique_lock<std::mutex> lock(lease_mutex_);
            has_leases = !held_leases_.empty();
        }
        if (!has_leases) continue;

        dfs::master::ClientHeartbeatRequest req;
        req.set_client_id(config_.client_id);

        dfs::master::ClientHeartbeatResponse resp;
        grpc::ClientContext ctx;
        ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(config_.timeout_ms));

        auto status = master_stub_->ClientHeartbeat(&ctx, req, &resp);
        if (status.ok() && resp.status().code() == 0) {
            for (int i = 0; i < resp.leases_to_recall_size(); ++i) {
                std::string recall_path = resp.leases_to_recall(i);
                std::thread([this, recall_path]() {
                    process_recall(recall_path);
                }).detach();
            }
        }
    }
}

void DFSClient::process_recall(const std::string& path) {
    std::string norm_path = utils::normalize_path(path);
    HeldLease target;
    bool found = false;

    {
        std::unique_lock<std::mutex> lock(lease_mutex_);
        auto it = held_leases_.find(norm_path);
        if (it != held_leases_.end()) {
            target = it->second;
            found = true;
        }
    }

    if (!found) return;

    spdlog::info("[lease-recall] Recalled lease for {} type={}", norm_path, target.lease_type);

    // Call ReleaseLease
    release_lease_client(norm_path, target.lease_type);
}

dfs::chunk::ChunkService::Stub* DFSClient::get_chunk_stub(const std::string& address) {
    auto it = chunk_stubs_.find(address);
    if (it != chunk_stubs_.end()) {
        return it->second.get();
    }

    auto channel = grpc::CreateChannel(address, grpc::InsecureChannelCredentials());
    auto stub = dfs::chunk::ChunkService::NewStub(channel);
    auto* raw = stub.get();
    chunk_stubs_[address] = std::move(stub);
    return raw;
}

bool DFSClient::create_file(const std::string& path) {
    dfs::master::CreateFileRequest req;
    req.set_path(utils::normalize_path(path));

    dfs::master::CreateFileResponse resp;
    grpc::ClientContext ctx;
    ctx.set_deadline(std::chrono::system_clock::now() +
                     std::chrono::milliseconds(config_.timeout_ms));

    auto status = master_stub_->CreateFile(&ctx, req, &resp);
    if (!status.ok()) {
        spdlog::error("CreateFile RPC failed: {}", status.error_message());
        return false;
    }

    if (resp.status().code() != 0) {
        spdlog::error("CreateFile failed: {}", resp.status().message());
        return false;
    }

    return true;
}

bool DFSClient::delete_file(const std::string& path) {
    dfs::master::DeleteFileRequest req;
    req.set_path(utils::normalize_path(path));

    dfs::master::DeleteFileResponse resp;
    grpc::ClientContext ctx;
    ctx.set_deadline(std::chrono::system_clock::now() +
                     std::chrono::milliseconds(config_.timeout_ms));

    auto status = master_stub_->DeleteFile(&ctx, req, &resp);
    if (!status.ok()) {
        spdlog::error("DeleteFile RPC failed: {}", status.error_message());
        return false;
    }

    return resp.status().code() == 0;
}

bool DFSClient::mkdir(const std::string& path) {
    dfs::master::MkdirRequest req;
    req.set_path(utils::normalize_path(path));

    dfs::master::MkdirResponse resp;
    grpc::ClientContext ctx;
    ctx.set_deadline(std::chrono::system_clock::now() +
                     std::chrono::milliseconds(config_.timeout_ms));

    auto status = master_stub_->Mkdir(&ctx, req, &resp);
    if (!status.ok()) {
        spdlog::error("Mkdir RPC failed: {}", status.error_message());
        return false;
    }

    if (resp.status().code() != 0) {
        spdlog::error("Mkdir failed: {}", resp.status().message());
        return false;
    }

    return true;
}

bool DFSClient::get_file_info(const std::string& path, FileInfo& out) {
    dfs::master::GetFileInfoRequest req;
    req.set_path(utils::normalize_path(path));

    dfs::master::GetFileInfoResponse resp;
    grpc::ClientContext ctx;
    ctx.set_deadline(std::chrono::system_clock::now() +
                     std::chrono::milliseconds(config_.timeout_ms));

    auto status = master_stub_->GetFileInfo(&ctx, req, &resp);
    if (!status.ok()) {
        spdlog::error("GetFileInfo RPC failed: {}", status.error_message());
        return false;
    }

    if (resp.status().code() != 0) {
        return false;
    }

    out.path = resp.metadata().path();
    out.file_size = resp.metadata().file_size();
    out.is_directory = resp.metadata().is_directory();
    out.created_at = resp.metadata().created_at();
    out.modified_at = resp.metadata().modified_at();
    out.checksum = resp.metadata().checksum();
    out.file_version = resp.metadata().file_version();
    return true;
}

bool DFSClient::list_directory(const std::string& path, std::vector<FileInfo>& out) {
    dfs::master::ListDirectoryRequest req;
    req.set_path(utils::normalize_path(path));

    dfs::master::ListDirectoryResponse resp;
    grpc::ClientContext ctx;
    ctx.set_deadline(std::chrono::system_clock::now() +
                     std::chrono::milliseconds(config_.timeout_ms));

    auto status = master_stub_->ListDirectory(&ctx, req, &resp);
    if (!status.ok()) {
        spdlog::error("ListDirectory RPC failed: {}", status.error_message());
        return false;
    }

    if (resp.status().code() != 0) {
        spdlog::error("ListDirectory failed: {}", resp.status().message());
        return false;
    }

    out.clear();
    for (int i = 0; i < resp.entries_size(); ++i) {
        FileInfo fi;
        fi.path = resp.entries(i).path();
        fi.file_size = resp.entries(i).file_size();
        fi.is_directory = resp.entries(i).is_directory();
        fi.created_at = resp.entries(i).created_at();
        fi.modified_at = resp.entries(i).modified_at();
        fi.checksum = resp.entries(i).checksum();
        fi.file_version = resp.entries(i).file_version();
        out.push_back(fi);
    }

    return true;
}

bool DFSClient::write_file(const std::string& path, const std::string& data) {
    std::string norm_path = utils::normalize_path(path);
    if (!acquire_lease_client(norm_path, dfs::master::LeaseType::LEASE_EW)) {
        spdlog::error("Write failed: unable to acquire Exclusive Write lease on {}", norm_path);
        return false;
    }
    int64_t chunk_size = config_.chunk_size_bytes;
    int64_t total_size = static_cast<int64_t>(data.size());
    int64_t num_chunks = (total_size + chunk_size - 1) / chunk_size;

    if (num_chunks == 0) num_chunks = 1;

    std::string tenant_key = dfs::crypto::from_hex(config_.tenant_root_key_hex);

    for (int64_t i = 0; i < num_chunks; ++i) {
        // 1. Extract chunk data
        int64_t offset = i * chunk_size;
        int64_t len = std::min(chunk_size, total_size - offset);
        std::string chunk_data = data.substr(offset, len);

        // 2. Convergent Encryption
        std::string key = dfs::crypto::derive_convergent_key(chunk_data);
        std::string iv = dfs::crypto::derive_convergent_iv(key, "chunk-iv-salt");
        std::string ciphertext;
        std::string tag;
        if (!dfs::crypto::aes_gcm_encrypt(chunk_data, key, iv, ciphertext, tag)) {
            spdlog::error("Failed to encrypt chunk data for chunk {}", i);
            return false;
        }

        // Payload to store on ChunkServer: IV (12) + Tag (16) + Ciphertext
        std::string stored_payload = iv + tag + ciphertext;
        std::string storage_address = sha256_hex(stored_payload);

        // 3. Key Wrapping
        std::string wrapped_key_bin;
        if (!dfs::crypto::wrap_key(key, tenant_key, wrapped_key_bin)) {
            spdlog::error("Failed to wrap convergent key for chunk {}", i);
            return false;
        }
        std::string wrapped_key_hex = dfs::crypto::to_hex(wrapped_key_bin);

        // 4. Ask master to allocate chunk
        dfs::master::AllocateChunkRequest alloc_req;
        alloc_req.set_file_path(norm_path);
        alloc_req.set_chunk_index(i);
        alloc_req.set_chunk_checksum(storage_address);
        alloc_req.set_wrapped_key(wrapped_key_hex);
        alloc_req.set_client_owner(config_.client_owner);

        dfs::master::AllocateChunkResponse alloc_resp;
        grpc::ClientContext alloc_ctx;
        alloc_ctx.set_deadline(std::chrono::system_clock::now() +
                               std::chrono::milliseconds(config_.timeout_ms));

        auto alloc_status = master_stub_->AllocateChunk(&alloc_ctx, alloc_req, &alloc_resp);
        if (!alloc_status.ok() || alloc_resp.status().code() != 0) {
            spdlog::error("Failed to allocate chunk {} for {}: {}",
                         i, norm_path,
                         alloc_status.ok() ? alloc_resp.status().message()
                                           : alloc_status.error_message());
            return false;
        }

        if (alloc_resp.locations_size() == 0) {
            spdlog::error("No chunk servers available for chunk {}", i);
            return false;
        }

        // If chunk already exists in global deduplication database, bypass upload
        if (alloc_resp.already_exists()) {
            spdlog::info("[dedup-client] Chunk {} already exists; bypassing upload", i);
        } else {
            // Write to primary chunk server (with chain replication)
            std::string primary_addr = alloc_resp.locations(0).address();
            auto* stub = get_chunk_stub(primary_addr);

            dfs::chunk::WriteChunkRequest write_req;
            write_req.mutable_handle()->set_chunk_id(alloc_resp.handle().chunk_id());
            write_req.set_offset(0);
            write_req.set_data(stored_payload);
            write_req.set_version(alloc_resp.version());

            // Add remaining locations as forward targets
            for (int j = 1; j < alloc_resp.locations_size(); ++j) {
                auto* fwd = write_req.add_forward_to();
                fwd->set_server_id(alloc_resp.locations(j).server_id());
                fwd->set_address(alloc_resp.locations(j).address());
            }

            dfs::chunk::WriteChunkResponse write_resp;
            grpc::ClientContext write_ctx;
            write_ctx.set_deadline(std::chrono::system_clock::now() +
                                   std::chrono::seconds(30));

            auto write_status = stub->WriteChunk(&write_ctx, write_req, &write_resp);
            if (!write_status.ok() || write_resp.status().code() != 0) {
                spdlog::error("Failed to write chunk {} to {}", i, primary_addr);
                return false;
            }
        }

        // 5. Report completed write to master
        dfs::master::ReportCompletedWriteRequest report_req;
        report_req.set_file_path(norm_path);
        report_req.set_chunk_index(i);
        report_req.mutable_handle()->set_chunk_id(alloc_resp.handle().chunk_id());
        report_req.set_bytes_written(len);
        report_req.set_chunk_checksum(storage_address);

        dfs::master::ReportCompletedWriteResponse report_resp;
        grpc::ClientContext report_ctx;
        report_ctx.set_deadline(std::chrono::system_clock::now() +
                                std::chrono::milliseconds(config_.timeout_ms));

        master_stub_->ReportCompletedWrite(&report_ctx, report_req, &report_resp);

        spdlog::debug("Wrote chunk {}/{} ({} bytes) for {}",
                      i + 1, num_chunks, len, norm_path);
    }

    spdlog::debug("Successfully wrote {} bytes to {}", total_size, norm_path);
    return true;
}

bool DFSClient::read_file(const std::string& path, std::string& data) {
    std::string norm_path = utils::normalize_path(path);
    if (!acquire_lease_client(norm_path, dfs::master::LeaseType::LEASE_SR)) {
        spdlog::error("Read failed: unable to acquire Shared Read lease on {}", norm_path);
        return false;
    }

    // Get file info with chunk locations in a single RPC
    dfs::master::GetFileInfoRequest info_req;
    info_req.set_path(norm_path);

    dfs::master::GetFileInfoResponse info_resp;
    grpc::ClientContext info_ctx;
    info_ctx.set_deadline(std::chrono::system_clock::now() +
                          std::chrono::milliseconds(config_.timeout_ms));

    auto info_status = master_stub_->GetFileInfo(&info_ctx, info_req, &info_resp);
    if (!info_status.ok() || info_resp.status().code() != 0) {
        spdlog::error("File not found: {}", norm_path);
        return false;
    }

    auto& meta = info_resp.metadata();
    if (meta.is_directory()) {
        spdlog::error("Cannot read directory: {}", norm_path);
        return false;
    }

    if (meta.file_size() == 0) {
        data.clear();
        return true;
    }

    data.clear();
    data.reserve(meta.file_size());
    int64_t chunk_size = config_.chunk_size_bytes;

    std::string tenant_key = dfs::crypto::from_hex(config_.tenant_root_key_hex);

    // Use chunk info from GetFileInfo response directly (skip GetChunkLocations RPC)
    for (int ci = 0; ci < meta.chunks_size(); ++ci) {
        auto& chunk_info = meta.chunks(ci);
        std::string chunk_id = chunk_info.handle().chunk_id();
        bool chunk_read = false;

        // Check cache first
        std::string cached_chunk;
        if (cache_get_fn_ && cache_get_fn_(chunk_id, cached_chunk)) {
            data.append(cached_chunk);
            chunk_read = true;
            continue;
        }

        std::string raw_payload;
        for (int j = 0; j < chunk_info.locations_size(); ++j) {
            std::string addr = chunk_info.locations(j).address();
            auto* stub = get_chunk_stub(addr);

            dfs::chunk::ReadChunkRequest read_req;
            read_req.mutable_handle()->set_chunk_id(chunk_id);
            read_req.set_offset(0);
            read_req.set_length(chunk_size + 12 + 16); // Account for IV + Tag overhead
            read_req.set_version(chunk_info.version());

            dfs::chunk::ReadChunkResponse read_resp;
            grpc::ClientContext read_ctx;
            read_ctx.set_deadline(std::chrono::system_clock::now() +
                                  std::chrono::seconds(30));

            auto read_status = stub->ReadChunk(&read_ctx, read_req, &read_resp);
            if (read_status.ok() && read_resp.status().code() == 0) {
                raw_payload = read_resp.data();
                chunk_read = true;
                break;
            }
        }

        if (!chunk_read) {
            spdlog::error("Failed to read chunk {} from any replica", ci);
            return false;
        }

        if (raw_payload.size() < 28) {
            spdlog::error("Invalid payload format retrieved from ChunkServer (too small)");
            return false;
        }

        std::string iv = raw_payload.substr(0, 12);
        std::string tag = raw_payload.substr(12, 16);
        std::string ciphertext = raw_payload.substr(28);

        // Unwrap key
        std::string wrapped_key_hex = chunk_info.wrapped_key();
        std::string wrapped_key_bin = dfs::crypto::from_hex(wrapped_key_hex);
        std::string key;
        if (!dfs::crypto::unwrap_key(wrapped_key_bin, tenant_key, key)) {
            spdlog::error("Failed to unwrap convergent key for chunk {}", chunk_id);
            return false;
        }

        // Decrypt GCM payload
        std::string decrypted_payload;
        if (!dfs::crypto::aes_gcm_decrypt(ciphertext, key, iv, tag, decrypted_payload)) {
            spdlog::error("Failed to decrypt GCM payload for chunk {}", chunk_id);
            return false;
        }

        // Handle decompression if compressed
        std::string decompressed_chunk;
        bool is_zstd = (decrypted_payload.size() >= 4 &&
                        static_cast<unsigned char>(decrypted_payload[0]) == 0x28 &&
                        static_cast<unsigned char>(decrypted_payload[1]) == 0xB5 &&
                        static_cast<unsigned char>(decrypted_payload[2]) == 0x2F &&
                        static_cast<unsigned char>(decrypted_payload[3]) == 0xFD);

        if (is_zstd) {
            if (!decompress_zstd(decrypted_payload, decompressed_chunk)) {
                spdlog::error("Failed to decompress chunk {}", chunk_id);
                return false;
            }
        } else {
            decompressed_chunk = std::move(decrypted_payload);
        }

        // Save to cache
        if (cache_put_fn_) {
            cache_put_fn_(chunk_id, decompressed_chunk);
        }

        data.append(decompressed_chunk);
    }

    spdlog::debug("Successfully read {} bytes from {}", data.size(), norm_path);
    return true;
}

bool DFSClient::append_file(const std::string& path, const std::string& data) {
    // For simplicity: read existing data, append, and write back
    // A production system would optimize this with record append
    std::string existing;
    read_file(path, existing);
    existing.append(data);
    return write_file(path, existing);
}

bool DFSClient::list_file_versions(const std::string& path, std::vector<FileVersionInfo>& out) {
    dfs::master::ListFileVersionsRequest req;
    req.set_file_path(utils::normalize_path(path));

    dfs::master::ListFileVersionsResponse resp;
    grpc::ClientContext ctx;
    ctx.set_deadline(std::chrono::system_clock::now() +
                     std::chrono::milliseconds(config_.timeout_ms));

    auto status = master_stub_->ListFileVersions(&ctx, req, &resp);
    if (!status.ok()) {
        spdlog::error("ListFileVersions RPC failed: {}", status.error_message());
        return false;
    }

    if (resp.status().code() != 0) {
        spdlog::error("ListFileVersions failed: {}", resp.status().message());
        return false;
    }

    out.clear();
    for (int i = 0; i < resp.versions_size(); ++i) {
        FileVersionInfo vi;
        vi.version = resp.versions(i).version();
        vi.file_size = resp.versions(i).file_size();
        vi.modified_at = resp.versions(i).modified_at();
        vi.checksum = resp.versions(i).checksum();
        out.push_back(vi);
    }
    return true;
}

bool DFSClient::restore_file_version(const std::string& path, int64_t version) {
    dfs::master::RestoreFileVersionRequest req;
    req.set_file_path(utils::normalize_path(path));
    req.set_version(version);

    dfs::master::RestoreFileVersionResponse resp;
    grpc::ClientContext ctx;
    ctx.set_deadline(std::chrono::system_clock::now() +
                     std::chrono::milliseconds(config_.timeout_ms));

    auto status = master_stub_->RestoreFileVersion(&ctx, req, &resp);
    if (!status.ok()) {
        spdlog::error("RestoreFileVersion RPC failed: {}", status.error_message());
        return false;
    }

    if (resp.status().code() != 0) {
        spdlog::error("RestoreFileVersion failed: {}", resp.status().message());
        return false;
    }

    return true;
}

void DFSClient::set_decompress_callback(DecompressCallback fn) {
    decompress_fn_ = std::move(fn);
}

void DFSClient::set_cache_callbacks(CacheGetCallback get_fn, CachePutCallback put_fn) {
    cache_get_fn_ = std::move(get_fn);
    cache_put_fn_ = std::move(put_fn);
}

}  // namespace client
}  // namespace dfs
