#include "master/master_service.h"
#include "master/master_server.h"

#include <spdlog/spdlog.h>
#include <nlohmann/json.hpp>
#include "common/utils.h"

namespace dfs {
namespace master {

MasterServiceImpl::MasterServiceImpl(MasterServer* server) : server_(server) {}

grpc::Status MasterServiceImpl::CreateFile(
    grpc::ServerContext* ctx,
    const dfs::master::CreateFileRequest* req,
    dfs::master::CreateFileResponse* resp)
{
    auto* status = resp->mutable_status();

    if (!server_->raft().is_leader()) {
        status->set_code(1);
        status->set_message("Not leader. Leader is: " + server_->raft().leader_id());
        return grpc::Status::OK;
    }

    std::string path = utils::normalize_path(req->path());

    // Propose through Raft
    nlohmann::json cmd;
    cmd["path"] = path;
    cmd["owner"] = req->owner().empty() ? "system" : req->owner();
    cmd["permissions"] = req->permissions().empty() ? "rw-r--r--" : req->permissions();
    auto future = server_->raft().propose("create_file", cmd.dump());

    // Wait for commit
    bool committed = future.get();
    if (!committed) {
        status->set_code(2);
        status->set_message("Failed to commit create_file");
        return grpc::Status::OK;
    }

    // Return metadata
    FileEntry entry;
    if (server_->metadata().get_file(path, entry)) {
        status->set_code(0);
        auto* meta = resp->mutable_metadata();
        meta->set_path(entry.path);
        meta->set_file_size(entry.file_size);
        meta->set_is_directory(entry.is_directory);
        meta->set_created_at(entry.created_at);
        meta->set_modified_at(entry.modified_at);
        meta->set_owner(entry.owner);
        meta->set_permissions(entry.permissions);
        meta->set_file_version(entry.file_version);
        meta->set_checksum(entry.checksum);
        meta->set_chunk_size(server_->config().chunk_size_bytes);
    } else {
        status->set_code(3);
        status->set_message("File creation failed (parent may not exist)");
    }

    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::DeleteFile(
    grpc::ServerContext* ctx,
    const dfs::master::DeleteFileRequest* req,
    dfs::master::DeleteFileResponse* resp)
{
    auto* status = resp->mutable_status();

    if (!server_->raft().is_leader()) {
        status->set_code(1);
        status->set_message("Not leader. Leader is: " + server_->raft().leader_id());
        return grpc::Status::OK;
    }

    std::string path = utils::normalize_path(req->path());

    nlohmann::json cmd;
    cmd["path"] = path;
    auto future = server_->raft().propose("delete_file", cmd.dump());

    bool committed = future.get();
    if (!committed) {
        status->set_code(2);
        status->set_message("Failed to commit delete_file");
        return grpc::Status::OK;
    }

    status->set_code(0);
    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::GetFileInfo(
    grpc::ServerContext* ctx,
    const dfs::master::GetFileInfoRequest* req,
    dfs::master::GetFileInfoResponse* resp)
{
    auto* status = resp->mutable_status();
    std::string path = utils::normalize_path(req->path());

    FileEntry entry;
    if (!server_->metadata().get_file(path, entry)) {
        status->set_code(1);
        status->set_message("File not found: " + path);
        return grpc::Status::OK;
    }

    status->set_code(0);
    auto* meta = resp->mutable_metadata();
    meta->set_path(entry.path);
    meta->set_file_size(entry.file_size);
    meta->set_is_directory(entry.is_directory);
    meta->set_created_at(entry.created_at);
    meta->set_modified_at(entry.modified_at);
    meta->set_owner(entry.owner);
    meta->set_permissions(entry.permissions);
    meta->set_file_version(entry.file_version);
    meta->set_checksum(entry.checksum);
    meta->set_chunk_size(server_->config().chunk_size_bytes);

    // Fill in chunk info
    for (auto& [idx, chunk_id] : entry.chunks) {
        auto* ci = meta->add_chunks();
        ci->mutable_handle()->set_chunk_id(chunk_id);
        ci->set_version(server_->chunks().get_chunk_version(chunk_id));

        auto wkit = entry.wrapped_keys.find(idx);
        if (wkit != entry.wrapped_keys.end()) {
            ci->set_wrapped_key(wkit->second);
        }

        auto locs = server_->chunks().get_chunk_locations(chunk_id);
        for (auto& [sid, addr] : locs) {
            auto* loc = ci->add_locations();
            loc->set_server_id(sid);
            loc->set_address(addr);
        }
    }

    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::ListDirectory(
    grpc::ServerContext* ctx,
    const dfs::master::ListDirectoryRequest* req,
    dfs::master::ListDirectoryResponse* resp)
{
    auto* status = resp->mutable_status();
    std::string path = utils::normalize_path(req->path());

    if (!server_->metadata().is_directory(path)) {
        status->set_code(1);
        status->set_message("Not a directory: " + path);
        return grpc::Status::OK;
    }

    auto entries = server_->metadata().list_directory(path);
    status->set_code(0);

    for (auto& e : entries) {
        auto* meta = resp->add_entries();
        meta->set_path(e.path);
        meta->set_file_size(e.file_size);
        meta->set_is_directory(e.is_directory);
        meta->set_created_at(e.created_at);
        meta->set_modified_at(e.modified_at);
    }

    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::Mkdir(
    grpc::ServerContext* ctx,
    const dfs::master::MkdirRequest* req,
    dfs::master::MkdirResponse* resp)
{
    auto* status = resp->mutable_status();

    if (!server_->raft().is_leader()) {
        status->set_code(1);
        status->set_message("Not leader. Leader is: " + server_->raft().leader_id());
        return grpc::Status::OK;
    }

    std::string path = utils::normalize_path(req->path());

    nlohmann::json cmd;
    cmd["path"] = path;
    auto future = server_->raft().propose("mkdir", cmd.dump());

    bool committed = future.get();
    if (!committed) {
        status->set_code(2);
        status->set_message("Failed to commit mkdir");
        return grpc::Status::OK;
    }

    status->set_code(0);
    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::AllocateChunk(
    grpc::ServerContext* ctx,
    const dfs::master::AllocateChunkRequest* req,
    dfs::master::AllocateChunkResponse* resp)
{
    auto* status = resp->mutable_status();

    if (!server_->raft().is_leader()) {
        status->set_code(1);
        status->set_message("Not leader. Leader is: " + server_->raft().leader_id());
        return grpc::Status::OK;
    }

    std::string path = utils::normalize_path(req->file_path());
    std::string checksum = req->chunk_checksum();

    std::string chunk_id;
    int64_t version = 1;
    std::vector<std::pair<std::string, std::string>> locations;
    bool already_exists = false;

    if (!checksum.empty()) {
        chunk_id = server_->chunks().get_chunk_by_checksum(checksum);
        if (!chunk_id.empty()) {
            locations = server_->chunks().get_chunk_locations(chunk_id);
            version = server_->chunks().get_chunk_version(chunk_id);
            already_exists = !locations.empty();
        }
    }

    FileEntry file_entry;
    if (server_->metadata().get_file(path, file_entry)) {
        if (!req->client_owner().empty() && file_entry.owner != req->client_owner()) {
            status->set_code(4);
            status->set_message("Permission denied: unauthorized existence probing");
            return grpc::Status::OK;
        }
    }

    if (!already_exists) {
        auto alloc = server_->chunks().allocate_chunk();
        if (alloc.locations.empty()) {
            status->set_code(3);
            status->set_message("No chunk servers available");
            return grpc::Status::OK;
        }
        chunk_id = alloc.chunk_id;
        version = alloc.version;
        locations = alloc.locations;
    }

    // Propose chunk assignment through Raft
    nlohmann::json cmd;
    cmd["path"] = path;
    cmd["chunk_index"] = req->chunk_index();
    cmd["chunk_id"] = chunk_id;
    cmd["wrapped_key"] = req->wrapped_key();
    auto future = server_->raft().propose("assign_chunk", cmd.dump());

    bool committed = future.get();
    if (!committed) {
        status->set_code(2);
        status->set_message("Failed to commit chunk allocation");
        return grpc::Status::OK;
    }

    status->set_code(0);
    resp->mutable_handle()->set_chunk_id(chunk_id);
    resp->set_version(version);
    resp->set_already_exists(already_exists);

    for (auto& [sid, addr] : locations) {
        auto* loc = resp->add_locations();
        loc->set_server_id(sid);
        loc->set_address(addr);
    }

    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::GetChunkLocations(
    grpc::ServerContext* ctx,
    const dfs::master::GetChunkLocationsRequest* req,
    dfs::master::GetChunkLocationsResponse* resp)
{
    auto* status = resp->mutable_status();
    std::string path = utils::normalize_path(req->file_path());

    std::string chunk_id = server_->metadata().get_chunk(path, req->chunk_index());
    if (chunk_id.empty()) {
        status->set_code(1);
        status->set_message("Chunk not found");
        return grpc::Status::OK;
    }

    auto locations = server_->chunks().get_chunk_locations(chunk_id);
    if (locations.empty()) {
        status->set_code(2);
        status->set_message("No live servers for chunk");
        return grpc::Status::OK;
    }

    status->set_code(0);
    resp->mutable_handle()->set_chunk_id(chunk_id);
    resp->set_version(server_->chunks().get_chunk_version(chunk_id));

    for (auto& [sid, addr] : locations) {
        auto* loc = resp->add_locations();
        loc->set_server_id(sid);
        loc->set_address(addr);
    }

    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::ReportCompletedWrite(
    grpc::ServerContext* ctx,
    const dfs::master::ReportCompletedWriteRequest* req,
    dfs::master::ReportCompletedWriteResponse* resp)
{
    auto* status = resp->mutable_status();

    if (!server_->raft().is_leader()) {
        status->set_code(1);
        status->set_message("Not leader");
        return grpc::Status::OK;
    }

    std::string path = utils::normalize_path(req->file_path());

    // Update file size through Raft
    nlohmann::json cmd;
    cmd["path"] = path;
    cmd["chunk_index"] = req->chunk_index();
    cmd["bytes_written"] = req->bytes_written();
    if (!req->chunk_checksum().empty()) {
        cmd["chunk_checksum"] = req->chunk_checksum();
        cmd["chunk_id"] = req->handle().chunk_id();
    }
    auto future = server_->raft().propose("update_file_size", cmd.dump());

    bool committed = future.get();
    status->set_code(committed ? 0 : 2);
    if (!committed) {
        status->set_message("Failed to commit file size update");
    } else if (!req->chunk_checksum().empty()) {
        server_->chunks().set_chunk_checksum(req->handle().chunk_id(), req->chunk_checksum());
    }

    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::Heartbeat(
    grpc::ServerContext* ctx,
    const dfs::master::HeartbeatRequest* req,
    dfs::master::HeartbeatResponse* resp)
{
    auto* status = resp->mutable_status();

    std::string server_id = req->server().server_id();
    std::string address = req->server().address();

    // Register if new
    server_->chunks().register_chunk_server(server_id, address);

    // Process heartbeat
    std::vector<std::string> chunk_ids(req->chunk_ids().begin(), req->chunk_ids().end());
    server_->chunks().handle_heartbeat(
        server_id,
        req->available_space_bytes(),
        req->num_chunks(),
        chunk_ids
    );

    // Query retired chunks for GC
    auto to_delete = server_->chunks().get_chunks_to_delete_for_server(server_id, chunk_ids);
    for (const auto& cid : to_delete) {
        resp->add_chunks_to_delete(cid);
    }

    status->set_code(0);
    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::ListFileVersions(
    grpc::ServerContext* ctx,
    const dfs::master::ListFileVersionsRequest* req,
    dfs::master::ListFileVersionsResponse* resp)
{
    auto* status = resp->mutable_status();
    if (!server_->raft().is_leader()) {
        status->set_code(1);
        status->set_message("Not leader");
        return grpc::Status::OK;
    }

    std::string path = utils::normalize_path(req->file_path());
    std::vector<FileEntry::FileVersion> history;
    if (!server_->metadata().get_file_versions(path, history)) {
        status->set_code(4);
        status->set_message("File not found");
        return grpc::Status::OK;
    }

    status->set_code(0);
    for (const auto& ver : history) {
        auto* info = resp->add_versions();
        info->set_version(ver.version);
        info->set_file_size(ver.file_size);
        info->set_modified_at(ver.modified_at);
        info->set_checksum(ver.checksum);
    }

    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::RestoreFileVersion(
    grpc::ServerContext* ctx,
    const dfs::master::RestoreFileVersionRequest* req,
    dfs::master::RestoreFileVersionResponse* resp)
{
    auto* status = resp->mutable_status();
    if (!server_->raft().is_leader()) {
        status->set_code(1);
        status->set_message("Not leader");
        return grpc::Status::OK;
    }

    std::string path = utils::normalize_path(req->file_path());
    int64_t version = req->version();

    nlohmann::json cmd;
    cmd["path"] = path;
    cmd["version"] = version;
    auto future = server_->raft().propose("restore_file_version", cmd.dump());

    bool committed = future.get();
    status->set_code(committed ? 0 : 2);
    if (!committed) {
        status->set_message("Failed to commit version rollback");
    }

    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::AcquireLease(
    grpc::ServerContext* ctx,
    const dfs::master::AcquireLeaseRequest* req,
    dfs::master::AcquireLeaseResponse* resp)
{
    auto* status = resp->mutable_status();
    if (!server_->raft().is_leader()) {
        status->set_code(1);
        status->set_message("Not leader");
        return grpc::Status::OK;
    }

    std::string path = utils::normalize_path(req->path());
    std::string client_id = req->client_id();
    dfs::master::LeaseType lease_type = req->lease_type();

    bool should_recall = false;
    bool conflict = server_->leases().check_conflict(path, client_id, lease_type, should_recall);

    if (conflict) {
        if (should_recall) {
            nlohmann::json recall_cmd;
            recall_cmd["path"] = path;
            server_->raft().propose("recall_lease", recall_cmd.dump());
            spdlog::info("[lease-acquire] Conflict on {} for client {}. Recall initiated.", path, client_id);
        }
        status->set_code(0);
        resp->set_granted(false);
        resp->set_ttl_secs(0);
        return grpc::Status::OK;
    }

    int64_t expiration_time = utils::now_sec() + 15;
    nlohmann::json cmd;
    cmd["path"] = path;
    cmd["client_id"] = client_id;
    cmd["lease_type"] = static_cast<int>(lease_type);
    cmd["expiration_time"] = expiration_time;

    auto future = server_->raft().propose("acquire_lease", cmd.dump());
    bool committed = future.get();

    status->set_code(committed ? 0 : 2);
    resp->set_granted(committed);
    resp->set_ttl_secs(committed ? 15 : 0);
    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::ReleaseLease(
    grpc::ServerContext* ctx,
    const dfs::master::ReleaseLeaseRequest* req,
    dfs::master::ReleaseLeaseResponse* resp)
{
    auto* status = resp->mutable_status();
    if (!server_->raft().is_leader()) {
        status->set_code(1);
        status->set_message("Not leader");
        return grpc::Status::OK;
    }

    std::string path = utils::normalize_path(req->path());
    std::string client_id = req->client_id();
    dfs::master::LeaseType lease_type = req->lease_type();

    nlohmann::json cmd;
    cmd["path"] = path;
    cmd["client_id"] = client_id;
    cmd["lease_type"] = static_cast<int>(lease_type);

    auto future = server_->raft().propose("release_lease", cmd.dump());
    bool committed = future.get();

    status->set_code(committed ? 0 : 2);
    return grpc::Status::OK;
}

grpc::Status MasterServiceImpl::ClientHeartbeat(
    grpc::ServerContext* ctx,
    const dfs::master::ClientHeartbeatRequest* req,
    dfs::master::ClientHeartbeatResponse* resp)
{
    auto* status = resp->mutable_status();
    if (!server_->raft().is_leader()) {
        status->set_code(1);
        status->set_message("Not leader");
        return grpc::Status::OK;
    }

    std::string client_id = req->client_id();
    int64_t expiration_time = utils::now_sec() + 15;

    nlohmann::json cmd;
    cmd["client_id"] = client_id;
    cmd["expiration_time"] = expiration_time;

    auto future = server_->raft().propose("renew_leases", cmd.dump());
    bool committed = future.get();

    status->set_code(committed ? 0 : 2);
    if (committed) {
        auto recalls = server_->leases().get_recalls_for_client(client_id);
        for (const auto& path : recalls) {
            resp->add_leases_to_recall(path);
        }
    }
    return grpc::Status::OK;
}

}  // namespace master
}  // namespace dfs
