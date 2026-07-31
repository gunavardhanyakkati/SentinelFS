#include "common/config.h"
#include "master/master_server.h"
#include "sentinelfs/metrics_http.h"
#include "sentinelfs/metrics_registry.h"
#include "sentinelfs/replication_manager.h"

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

    std::string config_path = "config/master.json";
    if (argc > 1) {
        config_path = argv[1];
    }

    try {
        auto config = dfs::load_master_config(config_path);
        dfs::master::MasterServer server(config);

        sentinelfs::MetricsRegistry registry;
        sentinelfs::ReplicationManager replication(
            &server.chunks(), config.chunk_size_bytes);

        sentinelfs::MetricsHttpServer metrics_server(config.metrics_port, [&]() {
            return registry.render();
        });

        std::signal(SIGINT, signal_handler);
        std::signal(SIGTERM, signal_handler);

        server.start();
        replication.start(config.heartbeat_interval_ms * 2);
        metrics_server.start();

        std::thread metrics_updater([&]() {
            while (!g_shutdown.load()) {
                registry.set_gauge("sentinelfs_chunks_total",
                                   static_cast<double>(server.chunks().count_chunks()));
                registry.set_gauge("sentinelfs_chunk_servers_live",
                                   static_cast<double>(server.chunks().count_live_servers()));
                registry.set_gauge("sentinelfs_chunk_servers_total",
                                   static_cast<double>(server.chunks().count_total_servers()));
                registry.set_gauge("sentinelfs_under_replicated_chunks",
                                   static_cast<double>(server.chunks().count_under_replicated()));
                registry.set_gauge("sentinelfs_replications_in_progress",
                                   static_cast<double>(replication.replications_in_progress()));
                registry.set_gauge("sentinelfs_raft_is_leader",
                                   server.raft().is_leader() ? 1.0 : 0.0);
                registry.set_gauge("sentinelfs_chunk_size_bytes",
                                   static_cast<double>(config.chunk_size_bytes));
                registry.set_gauge("sentinelfs_replications_completed_total",
                                   static_cast<double>(replication.replications_completed()));
                registry.set_gauge("sentinelfs_replications_failed_total",
                                   static_cast<double>(replication.replications_failed()));
                std::this_thread::sleep_for(std::chrono::seconds(5));
            }
        });

        spdlog::info("SentinelFS master running (metrics :{}/metrics)", config.metrics_port);

        while (!g_shutdown.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        spdlog::info("Shutting down SentinelFS master...");
        g_shutdown = true;
        if (metrics_updater.joinable()) metrics_updater.join();
        metrics_server.stop();
        replication.stop();
        server.stop();
    } catch (const std::exception& ex) {
        spdlog::error("Fatal error: {}", ex.what());
        return 1;
    }

    return 0;
}
