cmake_minimum_required(VERSION 3.16)
project(sentinelfs_layer2 VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(OpenSSL REQUIRED)
find_package(zstd CONFIG REQUIRED)

# Layer 1 client library (gRPC + protos)
add_subdirectory(
    ${CMAKE_CURRENT_SOURCE_DIR}/../layer1/base-storage
    ${CMAKE_BINARY_DIR}/layer1-base-storage
)

add_library(sentinelfs_sync_lib
    sync/sync_config.cpp
    sync/chunk_hasher.cpp
    sync/bandwidth_tracker.cpp
    sync/sync_state.cpp
    sync/change_queue.cpp
    sync/delta_sync_engine.cpp
    compression/zstd_compressor.cpp
    cache/lru_cache.cpp
)

target_include_directories(sentinelfs_sync_lib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(sentinelfs_sync_lib PUBLIC
    client_lib
    OpenSSL::Crypto
    zstd::libzstd_static
)

add_executable(sentinelfs_sync_daemon
    daemon/inotify_watcher.cpp
    daemon/sync_daemon.cpp
    daemon/main.cpp
)

target_link_libraries(sentinelfs_sync_daemon PRIVATE sentinelfs_sync_lib)

install(TARGETS sentinelfs_sync_daemon RUNTIME DESTINATION bin)
