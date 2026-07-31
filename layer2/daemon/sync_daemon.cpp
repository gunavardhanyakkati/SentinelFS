#include "daemon/sync_daemon.h"

#include "common/utils.h"

#include <spdlog/spdlog.h>
#include <sys/stat.h>

namespace sentinelfs {
namespace daemon {

SyncDaemon::SyncDaemon(sync::SyncConfig config)
    : config_(std::move(config))
    , state_(config_.state_file)
    , queue_(config_.queue_file)
    , engine_(config_, state_, bandwidth_)
    , watcher_(config_.watch_directory) {}

SyncDaemon::~SyncDaemon() {
    stop();
}

void SyncDaemon::start() {
    if (running_.exchange(true)) return;

    dfs::utils::ensure_directory(dfs::utils::parent_path(config_.state_file));
    dfs::utils::ensure_directory(dfs::utils::parent_path(config_.queue_file));
    state_.load();
    queue_.load();

    watcher_.set_callback([this](const WatchEvent& ev) { on_watch_event(ev); });
    if (!watcher_.start()) {
        running_ = false;
        throw std::runtime_error("Failed to start inotify watcher");
    }

    queue_thread_ = std::thread(&SyncDaemon::queue_loop, this);
    spdlog::info("SentinelFS sync daemon started — watch={}, master={}",
                 config_.watch_directory, config_.master_address);
}

void SyncDaemon::stop() {
    if (!running_.exchange(false)) return;
    watcher_.stop();
    if (queue_thread_.joinable()) queue_thread_.join();
    queue_.save();
    state_.save();
    auto& c = engine_.cache();
    spdlog::info("Sync daemon stopped. {} | Cache hits: {}, misses: {}, hit rate: {:.2f}%",
                 bandwidth_.summary(), c.hits(), c.misses(), c.hit_rate() * 100.0);
}

void SyncDaemon::poll(int timeout_ms) {
    if (running_) {
        watcher_.poll_once(timeout_ms);
    }
}

void SyncDaemon::on_watch_event(const WatchEvent& event) {
    sync::ChangeEvent change;
    change.local_path = event.path;
    change.remote_path = engine_.local_to_remote(event.path);
    change.timestamp_ms = dfs::utils::now_ms();

    switch (event.type) {
        case WatchEventType::Deleted:
            change.type = sync::ChangeType::Delete;
            break;
        default:
            change.type = sync::ChangeType::Upsert;
            break;
    }

    if (engine_.is_online()) {
        if (process_event(change)) {
            return;
        }
    }

    spdlog::warn("Queueing offline change: {} -> {}", change.local_path, change.remote_path);
    queue_.push(change);
    queue_.save();
}

bool SyncDaemon::process_event(const sync::ChangeEvent& event) {
    if (event.type == sync::ChangeType::Delete) {
        return engine_.sync_delete(event.remote_path);
    }

    struct stat st{};
    if (stat(event.local_path.c_str(), &st) != 0) {
        return true;  // file removed before sync
    }
    if (S_ISDIR(st.st_mode)) {
        return true;  // ignore directory events
    }

    auto result = engine_.sync_upsert(event.local_path, event.remote_path);
    if (!result.success) {
        spdlog::error("Sync failed for {}: {}", event.local_path, result.error);
    }
    return result.success;
}

void SyncDaemon::drain_queue() {
    if (!engine_.is_online()) return;

    auto pending = queue_.snapshot();
    if (pending.empty()) return;

    std::vector<sync::ChangeEvent> remaining;
    for (auto& event : pending) {
        if (process_event(event)) {
            spdlog::info("Replayed queued change for {}", event.local_path);
            continue;
        }
        event.retries++;
        if (event.retries < config_.max_retries) {
            remaining.push_back(event);
        } else {
            spdlog::error("Dropping change after {} retries: {}", config_.max_retries,
                          event.local_path);
        }
    }
    queue_.replace(remaining);
    queue_.save();
}

void SyncDaemon::queue_loop() {
    while (running_) {
        drain_queue();
        std::this_thread::sleep_for(std::chrono::milliseconds(config_.sync_interval_ms));
    }
}

}  // namespace daemon
}  // namespace sentinelfs
