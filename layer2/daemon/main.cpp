#include "daemon/sync_daemon.h"
#include "sync/sync_config.h"

#include <csignal>
#include <atomic>
#include <iostream>
#include <spdlog/spdlog.h>

static std::atomic<bool> g_shutdown{false};

static void signal_handler(int /*sig*/) {
    g_shutdown.store(true);
}

int main(int argc, char* argv[]) {
    spdlog::set_level(spdlog::level::info);

    std::string config_path = "config/sync_daemon.json";
    if (argc > 1) {
        config_path = argv[1];
    }

    try {
        auto config = sentinelfs::sync::load_sync_config(config_path);
        sentinelfs::daemon::SyncDaemon daemon(config);

        std::signal(SIGINT, signal_handler);
        std::signal(SIGTERM, signal_handler);

        daemon.start();

        while (!g_shutdown.load()) {
            daemon.poll(500);
        }

        daemon.stop();
    } catch (const std::exception& ex) {
        spdlog::error("Fatal: {}", ex.what());
        return 1;
    }

    return 0;
}
