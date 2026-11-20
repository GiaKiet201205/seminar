#pragma once
#include "lazy_candidates.h"
#include <functional>

struct LazyPruningOptions {
    bool forward = false, hall = false, arc = false;
    uint32_t failure_capacity = 0;
    uint32_t budget = 8192;
    uint64_t workspace_bytes = 8 * 1024 * 1024;
    uint32_t arc_max_depth = 3;
    bool containment = false;
    bool enabled() const { return forward || hall || arc || containment || failure_capacity; }
};

struct LazyPruningStats {
    uint64_t checks = 0, pruned = 0, visits = 0, empty_domain_pruned = 0;
    uint64_t failure_hits = 0, failure_inserts = 0, failure_resets = 0;
    uint64_t hall_checks = 0, hall_pruned = 0, arc_checks = 0, arc_pruned = 0;
    uint64_t budget_skips = 0, peak_domain_values = 0, peak_failure_entries = 0;
    uint64_t failure_bytes = 0;
    uint64_t containment_checks = 0, containment_pruned = 0;
    uint64_t arc_values_removed = 0, containment_values_removed = 0;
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
    uint32_t reduced_bound_ = UINT32_MAX;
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
    // Move one proven reduced domain into the next DFS frame. Empty means no
    // restriction. The per-call quota reserves room for one such domain/depth.
    std::vector<Vertex> takeDomain(uint32_t depth) {
        if (reduced_bound_ == UINT32_MAX || depth != reduced_bound_ + 1) return {};
        reduced_bound_ = UINT32_MAX;
        return std::move(domains_[depth]);
    }
    void discardDomains() { reduced_bound_ = UINT32_MAX; }
    bool check(uint32_t bound, const std::vector<Vertex>& mapping,
               const std::vector<bool>& used, const std::function<bool()>& cancelled);
};
