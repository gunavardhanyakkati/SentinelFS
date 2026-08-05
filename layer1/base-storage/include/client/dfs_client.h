#pragma once

#include <string>
#include <vector>
#include <memory>
#include <map>
#include <functional>

#include <grpcpp/grpcpp.h>

#include <thread>
#include <atomic>
#include <mutex>
#include "common/config.h"
#include "master.grpc.pb.h"
#include "chunk.grpc.pb.h"

namespace dfs {
namespace client {

class DFSClient {
public:
    explicit DFSClient(const ClientConfig& config);
    ~DFSClient();

    // Client-side distributed locking & lease operations
    bool acquire_lease_client(const std::string& path, dfs::master::LeaseType lease_type);
    bool release_lease_client(const std::string& path, dfs::master::LeaseType lease_type);

    // File operations
    bool create_file(const std::string& path);
    bool delete_file(const std::string& path);
    bool mkdir(const std::string& path);

    struct FileInfo {
        std::string path;
        int64_t file_size;
        bool is_directory;
        int64_t created_at;
        int64_t modified_at;
        std::string checksum;         // SentinelFS M3
        int64_t file_version = 1;      // SentinelFS M3
    };

    struct FileVersionInfo {
        int64_t version;
        int64_t file_size;
        int64_t modified_at;
        std::string checksum;
    };

    bool get_file_info(const std::string& path, FileInfo& out);
    bool list_directory(const std::string& path, std::vector<FileInfo>& out);

    // Data operations
    bool write_file(const std::string& path, const std::string& data);
    bool read_file(const std::string& path, std::string& data);

    // Append to file
    bool append_file(const std::string& path, const std::string& data);

    // Versioning operations
    bool list_file_versions(const std::string& path, std::vector<FileVersionInfo>& out);
    bool restore_file_version(const std::string& path, int64_t version);

    // Callbacks for Milestone 4 (Decompression & Caching)
    using DecompressCallback = std::function<bool(const std::string&, std::string&)>;
    using CacheGetCallback = std::function<bool(const std::string&, std::string&)>;
    using CachePutCallback = std::function<void(const std::string&, const std::string&)>;

    void set_decompress_callback(DecompressCallback fn);
    void set_cache_callbacks(CacheGetCallback get_fn, CachePutCallback put_fn);

private:
    // Lock state structures
    struct HeldLease {
        std::string path;
        dfs::master::LeaseType lease_type;
        bool dirty = false;
    };

    void heartbeat_loop();
    void process_recall(const std::string& path);

    // Get or create a chunk service stub for a given address
    dfs::chunk::ChunkService::Stub* get_chunk_stub(const std::string& address);

    ClientConfig config_;
    std::unique_ptr<dfs::master::MasterService::Stub> master_stub_;
    std::map<std::string, std::unique_ptr<dfs::chunk::ChunkService::Stub>> chunk_stubs_;

    DecompressCallback decompress_fn_ = nullptr;
    CacheGetCallback cache_get_fn_ = nullptr;
    CachePutCallback cache_put_fn_ = nullptr;

    // Heartbeat & Locking
    std::thread heartbeat_thread_;
    std::atomic<bool> heartbeat_running_{false};
    mutable std::mutex lease_mutex_;
    std::map<std::string, HeldLease> held_leases_; // path -> lease
};

}  // namespace client
}  // namespace dfs
