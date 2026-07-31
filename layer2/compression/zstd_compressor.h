#pragma once

#include <string>

namespace sentinelfs {
namespace compression {

class ZstdCompressor {
public:
    // Compress input data into output. Returns true on success.
    static bool compress(const std::string& input, std::string& output, int level = 3);

    // Decompress input data into output. Returns true on success.
    static bool decompress(const std::string& input, std::string& output);

    // Check if the data has the ZSTD magic header (0xFD2FB528)
    static bool is_compressed(const std::string& data);
};

}  // namespace compression
}  // namespace sentinelfs
