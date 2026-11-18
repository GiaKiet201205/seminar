#pragma once
#include "lazy_candidates.h"
#include <functional>

struct LazyPruningOptions {
    bool forward = false, hall = false, arc = false;
    uint32_t failure_capacity = 0;
    uint32_t budget = 8192;
    uint64_t workspace_bytes = 8 * 1024 * 1024;
    bool enabled() const { return forward || hall || arc || failure_capacity; }
};

struct LazyPruningStats {
    uint64_t checks = 0, pruned = 0, visits = 0;
    uint64_t failure_hits = 0, failure_inserts = 0, failure_resets = 0;
    uint64_t hall_checks = 0, hall_pruned = 0, arc_checks = 0, arc_pruned = 0;
    uint64_t budget_skips = 0, peak_domain_values = 0, peak_failure_entries = 0;
    uint64_t failure_bytes = 0;
};

// Necessary conditions only. Budget exhaustion always permits normal DFS.
class LazyPruner {
    const Graph* query_;
    Graph* data_;
    std::vector<Vertex> order_;
    bool homo_;
    LazyPruningOptions options_;
    std::vector<std::vector<uint32_t>> affected_;
    std::vector<Vertex> failure_keys_;
    std::vector<uint32_t> failure_lengths_;
    size_t key_words_ = 0, failure_slots_ = 0, failure_entries_ = 0;
    uint64_t domain_limit_ = 0;
    std::vector<std::vector<Vertex>> domains_;
    std::vector<Vertex> failureKey(uint32_t target, uint32_t bound,
                                  const std::vector<Vertex>& mapping) const;
    void remember(const std::vector<Vertex>& key);
    size_t failureSlot(const std::vector<Vertex>& key) const;
    bool knownFailure(const std::vector<Vertex>& key) const;
public:
    LazyCandidates candidates;
    LazyPruningStats stats;
    LazyPruner(const Graph* query, Graph* data, const std::vector<Vertex>& order,
               bool smallest_first, bool homo, LazyPruningOptions options);
    bool check(uint32_t bound, const std::vector<Vertex>& mapping,
               const std::vector<bool>& used, const std::function<bool()>& cancelled);
};
