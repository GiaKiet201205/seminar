#include "runtime_metrics.h"
#include <algorithm>
#include <cstdio>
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


MemorySnapshot memorySnapshot(const void* graph_mapping, uint64_t graph_bytes) {
    MemorySnapshot result;
    // Read status before allocating streams or parsing smaps. Values are sampled
    // sequentially; workers have already joined when output requests a snapshot.
    if (FILE* status = std::fopen("/proc/self/status", "r")) {
        char line[256];
        unsigned fields = 0;
        while (std::fgets(line, sizeof(line), status)) {
            unsigned long long kb = 0;
            if (std::sscanf(line, "VmRSS: %llu kB", &kb) == 1) { result.rss = kb * 1024; fields |= 1; }
            else if (std::sscanf(line, "RssAnon: %llu kB", &kb) == 1) { result.anonymous = kb * 1024; fields |= 2; }
            else if (std::sscanf(line, "RssFile: %llu kB", &kb) == 1) { result.file = kb * 1024; fields |= 4; }
            else if (std::sscanf(line, "RssShmem: %llu kB", &kb) == 1) { result.shared = kb * 1024; fields |= 8; }
        }
        std::fclose(status);
        result.process_available = fields == 15;
    }
    if (!graph_mapping || !graph_bytes) { result.graph_available = true; return result; }
    if (FILE* smaps = std::fopen("/proc/self/smaps", "r")) {
        char line[512];
        const uintptr_t begin = reinterpret_cast<uintptr_t>(graph_mapping), end = begin + graph_bytes;
        bool selected = false;
        while (std::fgets(line, sizeof(line), smaps)) {
            unsigned long start = 0, stop = 0;
            if (std::sscanf(line, "%lx-%lx", &start, &stop) == 2) {
                selected = start < end && stop > begin;
                continue;
            }
            if (!selected) continue;
            unsigned long long kb = 0;
            if (std::sscanf(line, "Rss: %llu kB", &kb) == 1) {
                result.graph_rss += kb * 1024;
                result.graph_available = true;
            } else if (std::sscanf(line, "Pss: %llu kB", &kb) == 1) result.graph_pss += kb * 1024;
        }
        std::fclose(smaps);
    }
    return result;
}
