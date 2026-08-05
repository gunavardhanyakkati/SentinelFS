#include "master/metadata_manager.h"

#include <functional>
#include <spdlog/spdlog.h>
#include <nlohmann/json.hpp>
#include "common/utils.h"

namespace dfs {
namespace master {

// Helper to serialize FileEntry to JSON
static nlohmann::json serialize_file_entry(const FileEntry& entry) {
    nlohmann::json je;
    je["path"] = entry.path;
    je["is_directory"] = entry.is_directory;
    je["file_size"] = entry.file_size;
    je["created_at"] = entry.created_at;
    je["modified_at"] = entry.modified_at;
    je["owner"] = entry.owner;
    je["permissions"] = entry.permissions;
    je["file_version"] = entry.file_version;
    je["checksum"] = entry.checksum;

    nlohmann::json chunks_json = nlohmann::json::object();
    for (auto& [idx, cid] : entry.chunks) {
        chunks_json[std::to_string(idx)] = cid;
    }
    je["chunks"] = chunks_json;

    nlohmann::json wrapped_keys_json = nlohmann::json::object();
    for (auto& [idx, wk] : entry.wrapped_keys) {
        wrapped_keys_json[std::to_string(idx)] = wk;
    }
    je["wrapped_keys"] = wrapped_keys_json;

    nlohmann::json history_json = nlohmann::json::array();
    for (auto& ver : entry.history) {
        nlohmann::json vj;
        vj["version"] = ver.version;
        vj["file_size"] = ver.file_size;
        vj["modified_at"] = ver.modified_at;
        vj["checksum"] = ver.checksum;
        nlohmann::json v_chunks_json = nlohmann::json::object();
        for (auto& [idx, cid] : ver.chunks) {
            v_chunks_json[std::to_string(idx)] = cid;
        }
        vj["chunks"] = v_chunks_json;

        nlohmann::json v_wrapped_keys_json = nlohmann::json::object();
        for (auto& [idx, wk] : ver.wrapped_keys) {
            v_wrapped_keys_json[std::to_string(idx)] = wk;
        }
        vj["wrapped_keys"] = v_wrapped_keys_json;

        history_json.push_back(vj);
    }
    je["history"] = history_json;
    return je;
}

// Helper to deserialize FileEntry from JSON
static FileEntry deserialize_file_entry(const nlohmann::json& je) {
    FileEntry entry;
    entry.path = je.value("path", "");
    entry.is_directory = je.value("is_directory", false);
    entry.file_size = je.value("file_size", (int64_t)0);
    entry.created_at = je.value("created_at", (int64_t)0);
    entry.modified_at = je.value("modified_at", (int64_t)0);
    entry.owner = je.value("owner", "system");
    entry.permissions = je.value("permissions", "rw-r--r--");
    entry.file_version = je.value("file_version", (int64_t)1);
    entry.checksum = je.value("checksum", "");

    if (je.contains("chunks")) {
        for (auto& [k, v] : je["chunks"].items()) {
            entry.chunks[std::stoll(k)] = v.get<std::string>();
        }
    }

    if (je.contains("wrapped_keys")) {
        for (auto& [k, v] : je["wrapped_keys"].items()) {
            entry.wrapped_keys[std::stoll(k)] = v.get<std::string>();
        }
    }

    if (je.contains("history")) {
        for (auto& vj : je["history"]) {
            FileEntry::FileVersion ver;
            ver.version = vj.value("version", (int64_t)1);
            ver.file_size = vj.value("file_size", (int64_t)0);
            ver.modified_at = vj.value("modified_at", (int64_t)0);
            ver.checksum = vj.value("checksum", "");
            if (vj.contains("chunks")) {
                for (auto& [k, v] : vj["chunks"].items()) {
                    ver.chunks[std::stoll(k)] = v.get<std::string>();
                }
            }
            if (vj.contains("wrapped_keys")) {
                for (auto& [k, v] : vj["wrapped_keys"].items()) {
                    ver.wrapped_keys[std::stoll(k)] = v.get<std::string>();
                }
            }
            entry.history.push_back(std::move(ver));
        }
    }
    return entry;
}

static std::set<std::string> get_unique_chunks(const FileEntry& entry) {
    std::set<std::string> chunks;
    for (const auto& [idx, cid] : entry.chunks) {
        if (!cid.empty()) chunks.insert(cid);
    }
    for (const auto& ver : entry.history) {
        for (const auto& [idx, cid] : ver.chunks) {
            if (!cid.empty()) chunks.insert(cid);
        }
    }
    return chunks;
}

MetadataManager::MetadataManager() : db_(nullptr) {}

MetadataManager::~MetadataManager() {
    delete db_;
}

void MetadataManager::init(const std::string& db_path) {
    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ != nullptr) return;

    leveldb::Options options;
    options.create_if_missing = true;

    leveldb::Status status = leveldb::DB::Open(options, db_path, &db_);
    if (!status.ok()) {
        spdlog::error("Failed to open LevelDB database at {}: {}", db_path, status.ToString());
        throw std::runtime_error("Failed to open LevelDB database: " + status.ToString());
    }

    spdlog::info("MetadataManager successfully opened LevelDB at {}", db_path);

    // Create root directory entry if not present
    std::string val;
    leveldb::Status root_status = db_->Get(leveldb::ReadOptions(), "/", &val);
    if (root_status.IsNotFound()) {
        FileEntry root;
        root.path = "/";
        root.is_directory = true;
        root.created_at = utils::now_sec();
        root.modified_at = root.created_at;

        std::string serialized = serialize_file_entry(root).dump();
        db_->Put(leveldb::WriteOptions(), "/", serialized);
        spdlog::info("Initialized root directory in LevelDB");
    }
}

bool MetadataManager::create_file(const std::string& path,
                                  const std::string& owner,
                                  const std::string& permissions) {
    std::string norm = utils::normalize_path(path);
    std::string parent = utils::parent_path(norm);

    if (!is_directory(parent)) {
        spdlog::warn("Parent directory does not exist: {}", parent);
        return false;
    }

    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return false;

    std::string val;
    if (db_->Get(leveldb::ReadOptions(), norm, &val).ok()) {
        spdlog::warn("File already exists: {}", norm);
        return false;
    }

    FileEntry entry;
    entry.path = norm;
    entry.is_directory = false;
    entry.file_size = 0;
    entry.owner = owner.empty() ? "system" : owner;
    entry.permissions = permissions.empty() ? "rw-r--r--" : permissions;
    entry.file_version = 1;
    entry.created_at = utils::now_sec();
    entry.modified_at = entry.created_at;

    std::string serialized = serialize_file_entry(entry).dump();
    leveldb::Status status = db_->Put(leveldb::WriteOptions(), norm, serialized);

    spdlog::debug("Created file in LevelDB: {}", norm);
    return status.ok();
}

bool MetadataManager::delete_file(const std::string& path, std::vector<std::string>* out_dereferenced_chunks) {
    std::string norm = utils::normalize_path(path);

    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return false;

    std::string val;
    leveldb::Status s = db_->Get(leveldb::ReadOptions(), norm, &val);
    if (!s.ok()) {
        return false;
    }

    FileEntry entry = deserialize_file_entry(nlohmann::json::parse(val));
    if (entry.is_directory) {
        spdlog::warn("Cannot delete directory with delete_file: {}", norm);
        return false;
    }

    if (out_dereferenced_chunks) {
        auto unique = get_unique_chunks(entry);
        out_dereferenced_chunks->assign(unique.begin(), unique.end());
    }

    leveldb::Status del_s = db_->Delete(leveldb::WriteOptions(), norm);
    return del_s.ok();
}

bool MetadataManager::mkdir(const std::string& path) {
    std::string norm = utils::normalize_path(path);
    if (norm == "/") return true;

    std::string parent = utils::parent_path(norm);
    if (!is_directory(parent)) {
        spdlog::warn("Parent directory does not exist: {}", parent);
        return false;
    }

    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return false;

    std::string val;
    if (db_->Get(leveldb::ReadOptions(), norm, &val).ok()) {
        spdlog::warn("Directory or file already exists: {}", norm);
        return false;
    }

    FileEntry entry;
    entry.path = norm;
    entry.is_directory = true;
    entry.file_size = 0;
    entry.created_at = utils::now_sec();
    entry.modified_at = entry.created_at;

    std::string serialized = serialize_file_entry(entry).dump();
    leveldb::Status s = db_->Put(leveldb::WriteOptions(), norm, serialized);
    return s.ok();
}

bool MetadataManager::exists(const std::string& path) const {
    std::string norm = utils::normalize_path(path);
    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return false;

    std::string val;
    return db_->Get(leveldb::ReadOptions(), norm, &val).ok();
}

bool MetadataManager::is_directory(const std::string& path) const {
    std::string norm = utils::normalize_path(path);
    if (norm == "/") return true;

    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return false;

    std::string val;
    if (!db_->Get(leveldb::ReadOptions(), norm, &val).ok()) {
        return false;
    }

    auto entry = deserialize_file_entry(nlohmann::json::parse(val));
    return entry.is_directory;
}

bool MetadataManager::get_file(const std::string& path, FileEntry& out) const {
    std::string norm = utils::normalize_path(path);
    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return false;

    std::string val;
    if (!db_->Get(leveldb::ReadOptions(), norm, &val).ok()) {
        return false;
    }

    out = deserialize_file_entry(nlohmann::json::parse(val));
    return true;
}

std::vector<FileEntry> MetadataManager::list_directory(const std::string& path) const {
    std::string norm = utils::normalize_path(path);
    std::vector<FileEntry> results;

    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return results;

    // Verify path itself is a directory
    if (norm != "/") {
        std::string parent_val;
        if (!db_->Get(leveldb::ReadOptions(), norm, &parent_val).ok()) {
            return results;
        }
        auto parent_entry = deserialize_file_entry(nlohmann::json::parse(parent_val));
        if (!parent_entry.is_directory) return results;
    }

    std::unique_ptr<leveldb::Iterator> it(db_->NewIterator(leveldb::ReadOptions()));
    std::string prefix = norm;
    if (prefix != "/") {
        prefix += "/";
    }

    for (it->Seek(prefix); it->Valid(); it->Next()) {
        std::string key_str = it->key().ToString();
        if (key_str == norm) continue;

        if (key_str.rfind(prefix, 0) != 0) {
            break; // Gone past prefix
        }

        std::string suffix = key_str.substr(prefix.size());
        if (suffix.find('/') == std::string::npos) {
            results.push_back(deserialize_file_entry(nlohmann::json::parse(it->value().ToString())));
        }
    }

    return results;
}

bool MetadataManager::set_chunk(const std::string& path, int64_t chunk_index,
                                const std::string& chunk_id, const std::string& wrapped_key,
                                std::vector<std::string>* out_dereferenced_chunks) {
    std::string norm = utils::normalize_path(path);
    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return false;

    std::string val;
    if (!db_->Get(leveldb::ReadOptions(), norm, &val).ok()) {
        return false;
    }

    FileEntry entry = deserialize_file_entry(nlohmann::json::parse(val));
    if (entry.is_directory) return false;

    if (entry.chunks.count(chunk_index)) {
        std::string old_chunk_id = entry.chunks[chunk_index];
        if (!old_chunk_id.empty() && old_chunk_id != chunk_id) {
            bool referenced_in_history = false;
            for (const auto& ver : entry.history) {
                for (const auto& [idx, cid] : ver.chunks) {
                    if (cid == old_chunk_id) {
                        referenced_in_history = true;
                        break;
                    }
                }
                if (referenced_in_history) break;
            }
            if (!referenced_in_history && out_dereferenced_chunks) {
                out_dereferenced_chunks->push_back(old_chunk_id);
            }
        }
    }

    entry.chunks[chunk_index] = chunk_id;
    if (!wrapped_key.empty()) {
        entry.wrapped_keys[chunk_index] = wrapped_key;
    }

    std::string serialized = serialize_file_entry(entry).dump();
    leveldb::Status s = db_->Put(leveldb::WriteOptions(), norm, serialized);
    return s.ok();
}

std::string MetadataManager::get_chunk(const std::string& path, int64_t chunk_index) const {
    std::string norm = utils::normalize_path(path);
    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return "";

    std::string val;
    if (!db_->Get(leveldb::ReadOptions(), norm, &val).ok()) return "";

    auto entry = deserialize_file_entry(nlohmann::json::parse(val));
    auto it = entry.chunks.find(chunk_index);
    return (it != entry.chunks.end()) ? it->second : "";
}

bool MetadataManager::update_file_size(const std::string& path, int64_t new_size) {
    std::string norm = utils::normalize_path(path);
    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return false;

    std::string val;
    if (!db_->Get(leveldb::ReadOptions(), norm, &val).ok()) return false;

    FileEntry entry = deserialize_file_entry(nlohmann::json::parse(val));
    entry.file_size = new_size;
    entry.modified_at = utils::now_sec();

    std::string serialized = serialize_file_entry(entry).dump();
    leveldb::Status s = db_->Put(leveldb::WriteOptions(), norm, serialized);
    return s.ok();
}

bool MetadataManager::bump_file_version(const std::string& path, const std::string& checksum,
                                        int retention_limit, std::vector<std::string>* out_dereferenced_chunks) {
    std::string norm = utils::normalize_path(path);
    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return false;

    std::string val;
    if (!db_->Get(leveldb::ReadOptions(), norm, &val).ok()) return false;

    FileEntry entry = deserialize_file_entry(nlohmann::json::parse(val));
    if (entry.is_directory) return false;

    FileEntry::FileVersion ver;
    ver.version = entry.file_version;
    ver.file_size = entry.file_size;
    ver.modified_at = entry.modified_at;
    ver.checksum = entry.checksum;
    ver.chunks = entry.chunks;
    ver.wrapped_keys = entry.wrapped_keys;

    entry.history.push_back(std::move(ver));

    while (entry.history.size() > static_cast<size_t>(retention_limit)) {
        auto old_ver = entry.history.front();
        entry.history.erase(entry.history.begin());

        if (out_dereferenced_chunks) {
            for (const auto& [idx, cid] : old_ver.chunks) {
                if (cid.empty()) continue;
                bool used = false;
                for (const auto& [cidx, ccid] : entry.chunks) {
                    if (ccid == cid) { used = true; break; }
                }
                if (!used) {
                    for (const auto& h_ver : entry.history) {
                        for (const auto& [cidx, ccid] : h_ver.chunks) {
                            if (ccid == cid) { used = true; break; }
                        }
                        if (used) break;
                    }
                }
                if (!used) {
                    out_dereferenced_chunks->push_back(cid);
                }
            }
        }
    }

    entry.file_version++;
    entry.checksum = checksum;
    entry.modified_at = utils::now_sec();

    std::string serialized = serialize_file_entry(entry).dump();
    leveldb::Status s = db_->Put(leveldb::WriteOptions(), norm, serialized);
    return s.ok();
}

bool MetadataManager::restore_file_version(const std::string& path, int64_t version,
                                           int retention_limit, std::vector<std::string>* out_dereferenced_chunks) {
    std::string norm = utils::normalize_path(path);
    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return false;

    std::string val;
    if (!db_->Get(leveldb::ReadOptions(), norm, &val).ok()) return false;

    FileEntry entry = deserialize_file_entry(nlohmann::json::parse(val));
    if (entry.is_directory) return false;

    auto it = std::find_if(entry.history.begin(), entry.history.end(),
                           [version](const FileEntry::FileVersion& v) {
                               return v.version == version;
                           });
    if (it == entry.history.end()) {
        spdlog::warn("Version {} not found in history of {}", version, norm);
        return false;
    }

    FileEntry::FileVersion target_ver = *it;

    FileEntry::FileVersion current_ver;
    current_ver.version = entry.file_version;
    current_ver.file_size = entry.file_size;
    current_ver.modified_at = entry.modified_at;
    current_ver.checksum = entry.checksum;
    current_ver.chunks = entry.chunks;
    current_ver.wrapped_keys = entry.wrapped_keys;

    entry.history.push_back(std::move(current_ver));

    entry.file_version = target_ver.version;
    entry.file_size = target_ver.file_size;
    entry.checksum = target_ver.checksum;
    entry.chunks = target_ver.chunks;
    entry.wrapped_keys = target_ver.wrapped_keys;
    entry.modified_at = utils::now_sec();

    while (entry.history.size() > static_cast<size_t>(retention_limit)) {
        auto old_ver = entry.history.front();
        entry.history.erase(entry.history.begin());

        if (out_dereferenced_chunks) {
            for (const auto& [idx, cid] : old_ver.chunks) {
                if (cid.empty()) continue;
                bool used = false;
                for (const auto& [cidx, ccid] : entry.chunks) {
                    if (ccid == cid) { used = true; break; }
                }
                if (!used) {
                    for (const auto& h_ver : entry.history) {
                        for (const auto& [cidx, ccid] : h_ver.chunks) {
                            if (ccid == cid) { used = true; break; }
                        }
                        if (used) break;
                    }
                }
                if (!used) {
                    out_dereferenced_chunks->push_back(cid);
                }
            }
        }
    }

    std::string serialized = serialize_file_entry(entry).dump();
    leveldb::Status s = db_->Put(leveldb::WriteOptions(), norm, serialized);
    return s.ok();
}

bool MetadataManager::get_file_versions(const std::string& path, std::vector<FileEntry::FileVersion>& out) const {
    std::string norm = utils::normalize_path(path);
    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return false;

    std::string val;
    if (!db_->Get(leveldb::ReadOptions(), norm, &val).ok()) return false;

    auto entry = deserialize_file_entry(nlohmann::json::parse(val));
    if (entry.is_directory) return false;

    out = entry.history;
    return true;
}

std::string MetadataManager::serialize() const {
    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return "[]";

    nlohmann::json j = nlohmann::json::array();
    std::unique_ptr<leveldb::Iterator> it(db_->NewIterator(leveldb::ReadOptions()));
    for (it->SeekToFirst(); it->Valid(); it->Next()) {
        j.push_back(nlohmann::json::parse(it->value().ToString()));
    }
    return j.dump();
}

void MetadataManager::deserialize(const std::string& data) {
    if (data.empty()) return;
    std::unique_lock<std::mutex> lock(db_mutex_);
    if (db_ == nullptr) return;

    std::vector<std::string> keys_to_delete;
    std::unique_ptr<leveldb::Iterator> it(db_->NewIterator(leveldb::ReadOptions()));
    for (it->SeekToFirst(); it->Valid(); it->Next()) {
        keys_to_delete.push_back(it->key().ToString());
    }
    it.reset();

    for (const auto& key : keys_to_delete) {
        db_->Delete(leveldb::WriteOptions(), key);
    }

    try {
        auto j = nlohmann::json::parse(data);
        for (auto& je : j) {
            std::string path = je.value("path", "");
            if (!path.empty()) {
                db_->Put(leveldb::WriteOptions(), path, je.dump());
            }
        }
    } catch (const std::exception& ex) {
        spdlog::error("Deserialization failed: {}", ex.what());
    }
}

}  // namespace master
}  // namespace dfs
