#pragma once
#include <cstdint>

uint64_t heapLimitBytes();
void applyHeapLimit(uint32_t megabytes);
uint64_t peakRssBytes();
