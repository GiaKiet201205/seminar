#pragma once
#include "../graph/graph.h"

struct StarCountStats {
    bool used = false;
    uint32_t incoming_leaves = 0, outgoing_leaves = 0, mutual_leaves = 0;
    uint64_t centers = 0, nonzero_centers = 0;
    uint64_t incoming_arc_visits = 0, outgoing_arc_visits = 0, reciprocal_checks = 0;
    uint64_t counter_peak_bytes = 0;
    double preparation_seconds = 0, counting_seconds = 0;
};

// Exact injective, non-induced counting for recognized stars with uniform leaf
// labels. Unsupported shapes return false and leave ordinary DFS responsible.
// This API enumerates no mappings; callers must not use it for mapping export.
bool countStarSummary(const Graph& query, const Graph& data,
                      uint64_t& count, StarCountStats& stats);
