#pragma once

#include <string>

namespace sentinelfs {
namespace sync {

// SHA-256 hex digest of data (for chunk change detection).
std::string sha256_hex(const std::string& data);

}  // namespace sync
}  // namespace sentinelfs
