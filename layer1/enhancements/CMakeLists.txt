add_library(sentinelfs_enhancements
    src/replication_manager.cpp
    src/metrics_registry.cpp
    src/metrics_http.cpp
)

target_include_directories(sentinelfs_enhancements PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/base-storage/include
)

target_link_libraries(sentinelfs_enhancements PUBLIC
    master_lib
    chunk_lib
    gRPC::grpc++
    spdlog::spdlog
)

add_executable(sentinelfs_master_server src/enhanced_master_main.cpp)
target_link_libraries(sentinelfs_master_server PRIVATE master_lib sentinelfs_enhancements)

add_executable(sentinelfs_chunk_server src/enhanced_chunk_main.cpp)
target_link_libraries(sentinelfs_chunk_server PRIVATE chunk_lib sentinelfs_enhancements)
