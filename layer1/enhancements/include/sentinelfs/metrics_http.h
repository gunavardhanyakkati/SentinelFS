#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace sentinelfs {

// Minimal HTTP server exposing GET /metrics (Prometheus text format).
class MetricsHttpServer {
public:
    using RenderFn = std::function<std::string()>;

    MetricsHttpServer(int port, RenderFn render_fn);
    ~MetricsHttpServer();

    void start();
    void stop();

private:
    void serve_loop();

    int port_;
    RenderFn render_fn_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    int listen_fd_{-1};
};

}  // namespace sentinelfs
