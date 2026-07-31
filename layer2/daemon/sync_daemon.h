#pragma once

#include "daemon/inotify_watcher.h"
#include "sync/bandwidth_tracker.h"
#include "sync/change_queue.h"
#include "sync/delta_sync_engine.h"
#include "sync/sync_config.h"
#include "sync/sync_state.h"

#include <atomic>
#include <thread>

namespace sentinelfs {
namespace daemon {

class SyncDaemon {
public:
    explicit SyncDaemon(sync::SyncConfig config);
    ~SyncDaemon();

    void start();
    void stop();
    void poll(int timeout_ms = 1000);

    const sync::BandwidthTracker& bandwidth() const { return bandwidth_; }

private:
    void on_watch_event(const WatchEvent& event);
    bool process_event(const sync::ChangeEvent& event);
    void queue_loop();
    void drain_queue();

    sync::SyncConfig config_;
    sync::SyncStateStore state_;
    sync::ChangeQueue queue_;
    sync::BandwidthTracker bandwidth_;
    sync::DeltaSyncEngine engine_;

    InotifyWatcher watcher_;
    std::thread queue_thread_;
    std::atomic<bool> running_{false};
};

}  // namespace daemon
}  // namespace sentinelfs
