#pragma once
#include "../graph/graph.h"

struct TriangleCountStats {
    bool used = false;
    uint64_t roots = 0, outgoing_arc_visits = 0, reciprocal_checks = 0;
    uint64_t oriented_edges = 0, intersections = 0, unique_triangles = 0;
    uint64_t streamed_roots = 0, peak_workspace_bytes = 0;
    double counting_seconds = 0;
};

// Count injective mappings of a same-label, loop-free, bidirected K3 exactly.
// Each unordered reciprocal triangle contributes 3! mappings. No incoming CSR
// or full mutual-edge index is built. Unsupported queries return false.
bool countReciprocalTriangles(const Graph& query, const Graph& data,
                              uint64_t workspace_bytes, uint64_t& count,
                              TriangleCountStats& stats);
