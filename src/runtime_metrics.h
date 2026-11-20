#pragma once
#include <cstdint>

uint64_t heapLimitBytes();
void applyHeapLimit(uint32_t megabytes);
uint64_t peakRssBytes();

// Current Linux /proc snapshot. This is not a decomposition of peak RSS.
struct MemorySnapshot {
    bool process_available = false, graph_available = false;
    uint64_t rss = 0, anonymous = 0, file = 0, shared = 0;
    uint64_t graph_rss = 0, graph_pss = 0;
};
MemorySnapshot memorySnapshot(const void* graph_mapping, uint64_t graph_bytes);
