#include "runtime_metrics.h"
#include <algorithm>
#include <stdexcept>
#include <sys/resource.h>

uint64_t heapLimitBytes() {
    rlimit limit;
    if (getrlimit(RLIMIT_DATA, &limit)) throw std::runtime_error("Cannot inspect allocation limit");
    return limit.rlim_cur == RLIM_INFINITY ? 0 : limit.rlim_cur;
}

void applyHeapLimit(uint32_t megabytes) {
    if (!megabytes) return;
    rlimit limit;
    if (getrlimit(RLIMIT_DATA, &limit)) throw std::runtime_error("Cannot inspect allocation limit");
    rlim_t requested = uint64_t(megabytes) * 1024 * 1024;
    if (limit.rlim_cur != RLIM_INFINITY) requested = std::min(requested, limit.rlim_cur);
    if (limit.rlim_max != RLIM_INFINITY) requested = std::min(requested, limit.rlim_max);
    limit.rlim_cur = requested;
    if (setrlimit(RLIMIT_DATA, &limit)) throw std::runtime_error("Cannot apply heap allocation limit");
}

uint64_t peakRssBytes() {
    struct rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) return 0;
    return uint64_t(usage.ru_maxrss) * 1024; // Linux reports ru_maxrss in KiB.
}

