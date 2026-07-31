#include "sentinelfs/metrics_http.h"

#include <spdlog/spdlog.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>
#include <vector>

namespace sentinelfs {

MetricsHttpServer::MetricsHttpServer(int port, RenderFn render_fn)
    : port_(port), render_fn_(std::move(render_fn)) {}

MetricsHttpServer::~MetricsHttpServer() {
    stop();
}

void MetricsHttpServer::start() {
    if (running_.exchange(true)) return;
    thread_ = std::thread(&MetricsHttpServer::serve_loop, this);
    spdlog::info("Prometheus metrics listening on :{}/metrics", port_);
}

void MetricsHttpServer::stop() {
    if (!running_.exchange(false)) return;
    if (listen_fd_ >= 0) {
        shutdown(listen_fd_, SHUT_RDWR);
        close(listen_fd_);
        listen_fd_ = -1;
    }
    if (thread_.joinable()) thread_.join();
}

void MetricsHttpServer::serve_loop() {
    listen_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0) {
        spdlog::error("Metrics socket() failed");
        running_ = false;
        return;
    }

    int opt = 1;
    setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(static_cast<uint16_t>(port_));

    if (bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        spdlog::error("Metrics bind() failed on port {}", port_);
        close(listen_fd_);
        listen_fd_ = -1;
        running_ = false;
        return;
    }

    if (listen(listen_fd_, 8) < 0) {
        spdlog::error("Metrics listen() failed");
        close(listen_fd_);
        listen_fd_ = -1;
        running_ = false;
        return;
    }

    while (running_) {
        int client = accept(listen_fd_, nullptr, nullptr);
        if (client < 0) {
            if (running_) spdlog::warn("Metrics accept() failed");
            continue;
        }

        char buf[1024];
        ssize_t n = recv(client, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            buf[n] = '\0';
            std::string req(buf, static_cast<size_t>(n));
            bool is_metrics = req.rfind("GET /metrics", 0) == 0;

            std::string body = is_metrics ? render_fn_() : "Not Found\n";
            std::string status = is_metrics ? "200 OK" : "404 Not Found";
            std::string ctype = is_metrics ? "text/plain; version=0.0.4" : "text/plain";

            std::string response =
                "HTTP/1.1 " + status + "\r\n"
                "Content-Type: " + ctype + "\r\n"
                "Content-Length: " + std::to_string(body.size()) + "\r\n"
                "Connection: close\r\n\r\n" + body;
            send(client, response.data(), response.size(), 0);
        }
        close(client);
    }

    if (listen_fd_ >= 0) {
        close(listen_fd_);
        listen_fd_ = -1;
    }
}

}  // namespace sentinelfs
