#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <limits>
#include <optional>

class MatchCountOverflow final : public std::exception {
public:
    const char* what() const noexcept override {
        return "valid mapping count exceeds uint64_t; no complete count can be published";
    }
};

inline void addMatchCount(uint64_t& count, uint64_t amount = 1) {
    if (amount > std::numeric_limits<uint64_t>::max() - count) throw MatchCountOverflow();
    count += amount;
}

// A failed reservation never modifies the counter. CAS also prevents overflow
// when different workers reserve batches concurrently near the uint64 boundary.
inline uint64_t reserveMatchCount(std::atomic<uint64_t>& count, uint64_t requested,
                                  std::optional<uint64_t> limit) {
    uint64_t current = count.load(std::memory_order_relaxed);
    for (;;) {
        if (limit && current >= *limit) return 0;
        uint64_t take = limit ? std::min(requested, *limit - current) : requested;
        if (take > std::numeric_limits<uint64_t>::max() - current) throw MatchCountOverflow();
        if (count.compare_exchange_weak(current, current + take, std::memory_order_relaxed)) return take;
    }
}
