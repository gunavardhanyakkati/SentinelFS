#include "compression/zstd_compressor.h"

#include <zstd.h>
#include <cstring>
#include <stdexcept>
#include <cstdint>

namespace sentinelfs {
namespace compression {

bool ZstdCompressor::compress(const std::string& input, std::string& output, int level) {
    if (input.empty()) {
        output.clear();
        return true;
    }

    size_t const max_dst_size = ZSTD_compressBound(input.size());
    output.resize(max_dst_size);

    size_t const c_size = ZSTD_compress(
        &output[0], max_dst_size,
        input.data(), input.size(),
        level
    );

    if (ZSTD_isError(c_size)) {
        return false;
    }

    output.resize(c_size);
    return true;
}

bool ZstdCompressor::decompress(const std::string& input, std::string& output) {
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
        // Fallback to 16MB maximum chunk buffer if size is not recorded in the frame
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

bool ZstdCompressor::is_compressed(const std::string& data) {
    if (data.size() < 4) {
        return false;
    }
    // ZSTD Magic Number is 0xFD2FB528
    uint32_t magic = 0;
    std::memcpy(&magic, data.data(), 4);
    return magic == 0xFD2FB528;
}

}  // namespace compression
}  // namespace sentinelfs
