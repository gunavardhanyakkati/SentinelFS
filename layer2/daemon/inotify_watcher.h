#pragma once

#include <functional>
#include <string>

namespace sentinelfs {
namespace daemon {

enum class WatchEventType {
    Created,
    Modified,
    Deleted,
    Moved
};

struct WatchEvent {
    WatchEventType type = WatchEventType::Modified;
    std::string path;
    std::string old_path;  // for moves
};

using WatchCallback = std::function<void(const WatchEvent&)>;

// Linux inotify directory watcher (recursive).
class InotifyWatcher {
public:
    explicit InotifyWatcher(std::string root_path);
    ~InotifyWatcher();

    void set_callback(WatchCallback cb);
    bool start();
    void stop();

    // Blocking poll; returns false when stopped.
    bool poll_once(int timeout_ms = 1000);

private:
    void watch_path(const std::string& path);
    void handle_event(char* buffer, int length);

    std::string root_path_;
    WatchCallback callback_;
    int fd_{-1};
    int wd_root_{-1};
    bool running_{false};
};

}  // namespace daemon
}  // namespace sentinelfs
