#pragma once

#include <atomic>
#include <map>
#include <mutex>
#include <string>

namespace sentinelfs {

// Thread-safe Prometheus-style metric registry (text exposition format).
class MetricsRegistry {
public:
    void set_gauge(const std::string& name, double value,
                   const std::map<std::string, std::string>& labels = {});
    void inc_counter(const std::string& name, double delta = 1.0,
                     const std::map<std::string, std::string>& labels = {});

    std::string render() const;

private:
    struct Key {
        std::string name;
        std::map<std::string, std::string> labels;
        bool operator<(const Key& o) const;
    };

    mutable std::mutex mutex_;
    std::map<Key, double> gauges_;
    std::map<Key, double> counters_;
};

}  // namespace sentinelfs
