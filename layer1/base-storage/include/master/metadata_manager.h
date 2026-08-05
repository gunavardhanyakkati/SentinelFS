#pragma once

#include <string>
#include <map>
#include <vector>
#include <mutex>
#include <shared_mutex>
#include <memory>
#include <cstdint>

#include <leveldb/db.h>
#include <mutex>
#include "common.pb.h"

namespace dfs {
namespace master {

struct FileEntry {
    struct FileVersion {
        int64_t version = 1;
        int64_t file_size = 0;
        int64_t modified_at = 0;
        std::string checksum;
        std::map<int64_t, std::string> chunks; // index -> chunk_id
        std::map<int64_t, std::string> wrapped_keys; // index -> wrapped_key hex
    };

    std::string path;
    bool is_directory = false;
    int64_t file_size = 0;
    int64_t created_at = 0;
    int64_t modified_at = 0;

    // SentinelFS M1 — enriched metadata
    std::string owner = "system";
    std::string permissions = "rw-r--r--";
    int64_t file_version = 1;
    std::string checksum;  // whole-file SHA-256 hex

    // chunk_index -> ChunkHandle (chunk_id)
    std::map<int64_t, std::string> chunks;
    std::map<int64_t, std::string> wrapped_keys; // index -> wrapped_key hex

    std::vector<FileVersion> history;  // SentinelFS M3 version history
};

// Persistent, disk-backed metadata manager for file namespace utilizing LevelDB
class MetadataManager {
public:
    MetadataManager();
    ~MetadataManager();

    // Initialize LevelDB storage
    void init(const std::string& db_path);

    bool create_file(const std::string& path,
                     const std::string& owner = "system",
                     const std::string& permissions = "rw-r--r--");
    bool delete_file(const std::string& path, std::vector<std::string>* out_dereferenced_chunks = nullptr);
    bool mkdir(const std::string& path);
    bool exists(const std::string& path) const;
    bool is_directory(const std::string& path) const;
    bool get_file(const std::string& path, FileEntry& out) const;
    std::vector<FileEntry> list_directory(const std::string& path) const;

    // Chunk mapping
    bool set_chunk(const std::string& path, int64_t chunk_index, const std::string& chunk_id, const std::string& wrapped_key, std::vector<std::string>* out_dereferenced_chunks = nullptr);
    std::string get_chunk(const std::string& path, int64_t chunk_index) const;
    bool update_file_size(const std::string& path, int64_t new_size);
    bool bump_file_version(const std::string& path, const std::string& checksum = "", int retention_limit = 10, std::vector<std::string>* out_dereferenced_chunks = nullptr);
    bool restore_file_version(const std::string& path, int64_t version, int retention_limit = 10, std::vector<std::string>* out_dereferenced_chunks = nullptr);
    bool get_file_versions(const std::string& path, std::vector<FileEntry::FileVersion>& out) const;

    // Serialization for Raft state machine apply
    std::string serialize() const;
    void deserialize(const std::string& data);

private:
    leveldb::DB* db_ = nullptr;
    mutable std::mutex db_mutex_;
};

}  // namespace master
}  // namespace dfs
