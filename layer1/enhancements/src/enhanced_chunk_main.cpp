#include "chunk/chunk_server.h"
#include "common/config.h"
#include "sentinelfs/metrics_http.h"
#include "sentinelfs/metrics_registry.h"

#include <spdlog/spdlog.h>

#include <atomic>
#include <csignal>
#include <thread>

static std::atomic<bool> g_shutdown{false};

static void signal_handler(int /*sig*/) {
    g_shutdown.store(true);
}

int main(int argc, char* argv[]) {
    spdlog::set_level(spdlog::level::info);

    std::string config_path = "config/chunk0.json";
    if (argc > 1) {
        config_path = argv[1];
    }

    try {
        auto config = dfs::load_chunk_config(config_path);
        dfs::chunk::ChunkServer server(config);

        sentinelfs::MetricsRegistry registry;
        sentinelfs::MetricsHttpServer metrics_server(config.metrics_port, [&]() {
            return registry.render();
        });

        std::signal(SIGINT, signal_handler);
        std::signal(SIGTERM, signal_handler);

        server.start();
        metrics_server.start();

        std::thread metrics_updater([&]() {
            while (!g_shutdown.load()) {
                registry.set_gauge("sentinelfs_chunks_stored",
                                   static_cast<double>(server.store().num_chunks()));
                registry.set_gauge("sentinelfs_storage_bytes_available",
                                   static_cast<double>(server.store().available_space()));
                std::this_thread::sleep_for(std::chrono::seconds(5));
            }
        });

        spdlog::info("SentinelFS chunk server running (metrics :{}/metrics)", config.metrics_port);

        while (!g_shutdown.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        spdlog::info("Shutting down SentinelFS chunk server...");
        g_shutdown = true;
        if (metrics_updater.joinable()) metrics_updater.join();
        metrics_server.stop();
        server.stop();
    } catch (const std::exception& ex) {
        spdlog::error("Fatal error: {}", ex.what());
        return 1;
    }

    return 0;
}
