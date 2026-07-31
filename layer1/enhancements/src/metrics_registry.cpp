#include "sentinelfs/metrics_registry.h"

#include <sstream>

namespace sentinelfs {

bool MetricsRegistry::Key::operator<(const Key& o) const {
    if (name != o.name) return name < o.name;
    return labels < o.labels;
}

void MetricsRegistry::set_gauge(const std::string& name, double value,
                                const std::map<std::string, std::string>& labels) {
    std::lock_guard<std::mutex> lock(mutex_);
    gauges_[Key{name, labels}] = value;
}

void MetricsRegistry::inc_counter(const std::string& name, double delta,
                                  const std::map<std::string, std::string>& labels) {
    std::lock_guard<std::mutex> lock(mutex_);
    counters_[Key{name, labels}] += delta;
}

static std::string format_labels(const std::map<std::string, std::string>& labels) {
    if (labels.empty()) return "";
    std::ostringstream oss;
    oss << "{";
    bool first = true;
    for (auto& [k, v] : labels) {
        if (!first) oss << ",";
        first = false;
        oss << k << "=\"" << v << "\"";
    }
    oss << "}";
    return oss.str();
}

std::string MetricsRegistry::render() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::ostringstream out;

    for (auto& [key, val] : gauges_) {
        out << "# TYPE " << key.name << " gauge\n";
        out << key.name << format_labels(key.labels) << " " << val << "\n";
    }
    for (auto& [key, val] : counters_) {
        out << "# TYPE " << key.name << " counter\n";
        out << key.name << format_labels(key.labels) << " " << val << "\n";
    }
    return out.str();
}

}  // namespace sentinelfs
