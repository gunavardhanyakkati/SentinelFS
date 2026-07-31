#include "daemon/inotify_watcher.h"

#include "common/utils.h"

#include <spdlog/spdlog.h>

#ifdef __linux__
#include <sys/inotify.h>
#include <sys/select.h>
#include <unistd.h>
#include <cstring>
#include <map>
#endif

namespace sentinelfs {
namespace daemon {

InotifyWatcher::InotifyWatcher(std::string root_path)
    : root_path_(std::move(root_path)) {}

InotifyWatcher::~InotifyWatcher() {
    stop();
}

void InotifyWatcher::set_callback(WatchCallback cb) {
    callback_ = std::move(cb);
}

bool InotifyWatcher::start() {
#ifdef __linux__
    if (running_) return true;

    if (!dfs::utils::ensure_directory(root_path_)) {
        spdlog::error("Watch directory does not exist: {}", root_path_);
        return false;
    }

    fd_ = inotify_init1(IN_NONBLOCK);
    if (fd_ < 0) {
        spdlog::error("inotify_init failed");
        return false;
    }

    uint32_t mask = IN_CREATE | IN_CLOSE_WRITE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO |
                    IN_ISDIR;
    wd_root_ = inotify_add_watch(fd_, root_path_.c_str(), mask);
    if (wd_root_ < 0) {
        spdlog::error("inotify_add_watch failed for {}", root_path_);
        close(fd_);
        fd_ = -1;
        return false;
    }

    running_ = true;
    spdlog::info("Watching {} for filesystem changes (inotify)", root_path_);
    return true;
#else
    spdlog::error("inotify is only supported on Linux");
    return false;
#endif
}

void InotifyWatcher::stop() {
#ifdef __linux__
    if (!running_) return;
    running_ = false;
    if (fd_ >= 0) {
        if (wd_root_ >= 0) inotify_rm_watch(fd_, wd_root_);
        close(fd_);
        fd_ = -1;
        wd_root_ = -1;
    }
#endif
}

bool InotifyWatcher::poll_once(int timeout_ms) {
#ifdef __linux__
    if (!running_ || fd_ < 0) return false;

    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(fd_, &fds);
    timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    int ret = select(fd_ + 1, &fds, nullptr, nullptr, &tv);
    if (ret <= 0) return running_;

    char buffer[4096];
    ssize_t len = read(fd_, buffer, sizeof(buffer));
    if (len > 0) {
        handle_event(buffer, static_cast<int>(len));
    }
    return running_;
#else
    (void)timeout_ms;
    return false;
#endif
}

void InotifyWatcher::handle_event(char* buffer, int length) {
#ifdef __linux__
    if (!callback_) return;

    int i = 0;
    while (i < length) {
        auto* event = reinterpret_cast<inotify_event*>(&buffer[i]);
        std::string name = event->len > 0 ? event->name : "";
        std::string full_path = root_path_;
        if (!full_path.empty() && full_path.back() != '/') full_path += '/';
        full_path += name;

        if (event->mask & IN_ISDIR) {
            if (event->mask & (IN_CREATE | IN_MOVED_TO)) {
                watch_path(full_path);
            }
            i += sizeof(inotify_event) + event->len;
            continue;
        }

        WatchEvent we;
        we.path = full_path;

        if (event->mask & IN_CREATE) {
            we.type = WatchEventType::Created;
        } else if (event->mask & IN_CLOSE_WRITE) {
            we.type = WatchEventType::Modified;
        } else if (event->mask & IN_DELETE) {
            we.type = WatchEventType::Deleted;
        } else if (event->mask & IN_MOVED_FROM) {
            we.type = WatchEventType::Moved;
        } else if (event->mask & IN_MOVED_TO) {
            we.type = WatchEventType::Created;
        } else {
            i += sizeof(inotify_event) + event->len;
            continue;
        }

        callback_(we);
        i += sizeof(inotify_event) + event->len;
    }
#endif
}

void InotifyWatcher::watch_path(const std::string& path) {
#ifdef __linux__
    if (fd_ < 0) return;
    uint32_t mask = IN_CREATE | IN_CLOSE_WRITE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO |
                    IN_ISDIR;
    inotify_add_watch(fd_, path.c_str(), mask);
#endif
}

}  // namespace daemon
}  // namespace sentinelfs
