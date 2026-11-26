#include "star_counter.h"
#include "checked_count.h"
#include <chrono>
#include <limits>

namespace {
struct StarPlan {
    Label center_label = 0, leaf_label = 0;
    uint32_t incoming = 0, outgoing = 0, mutual = 0;
};

bool recognize(const Graph& query, StarPlan& plan) {
    const uint32_t n = query.getVerticesCount();
    if (n < 3) return false;
    Vertex center = MAX_VERTEX_ID;
    for (Vertex u = 0; u < n; ++u) {
        if (query.checkEdgeExistence(u,u)) return false;
        if (query.getVertexDegree(u) == n - 1) center = u;
    }
    if (center == MAX_VERTEX_ID) return false;
    bool first = true;
    plan.center_label = query.getVertexLabel(center);
    for (Vertex u = 0; u < n; ++u) {
        if (u == center) continue;
        // A universal center and degree-one leaves exclude every leaf-leaf arc.
        if (query.getVertexDegree(u) != 1) return false;
        if (first) { plan.leaf_label = query.getVertexLabel(u); first = false; }
        else if (query.getVertexLabel(u) != plan.leaf_label) return false;
        bool in = query.checkEdgeExistence(u,center);
        bool out = query.checkEdgeExistence(center,u);
        if (in && out) ++plan.mutual;
        else if (in) ++plan.incoming;
        else if (out) ++plan.outgoing;
        else return false;
    }
    // Choosing at most one leaf from one exclusive-direction role admits a
    // positive, cancellation-free formula. More general mixed stars use DFS.
    return plan.incoming <= 1 || plan.outgoing <= 1;
}

uint64_t multiply(uint64_t left, uint64_t right) {
    if (left && right > std::numeric_limits<uint64_t>::max() / left) throw MatchCountOverflow();
    return left * right;
}

uint64_t falling(uint64_t available, uint32_t roles) {
    if (available < roles) return 0;
    uint64_t count = 1;
    for (uint32_t i = 0; i < roles; ++i) count = multiply(count,available-i);
    return count;
}

uint64_t oneCenter(uint64_t in, uint64_t out, uint64_t mutual, const StarPlan& p) {
    const uint64_t leaves = uint64_t(p.incoming) + p.outgoing + p.mutual;
    if (mutual < p.mutual || in < uint64_t(p.incoming) + p.mutual ||
        out < uint64_t(p.outgoing) + p.mutual || in + out - mutual < leaves) return 0;
    // Assign ordered reciprocal roles first. Those vertices belong to both
    // incoming and outgoing domains and must be removed from both.
    const uint64_t reciprocal_ways = falling(mutual,p.mutual);
    in -= p.mutual; out -= p.mutual; mutual -= p.mutual;
    uint64_t ways = 0;
    if (!p.incoming) ways = falling(out,p.outgoing);
    else if (!p.outgoing) ways = falling(in,p.incoming);
    else if (p.incoming == 1) {
        // Incoming-only choice: out available. Shared choice: out-1 available.
        // Positive terms avoid cancellation and false intermediate overflow.
        if (in > mutual) addMatchCount(ways,multiply(in-mutual,falling(out,p.outgoing)));
        if (mutual) addMatchCount(ways,multiply(mutual,falling(out-1,p.outgoing)));
    } else {
        if (out > mutual) addMatchCount(ways,multiply(out-mutual,falling(in,p.incoming)));
        if (mutual) addMatchCount(ways,multiply(mutual,falling(in-1,p.incoming)));
    }
    return multiply(reciprocal_ways,ways);
}
}

bool countStarSummary(const Graph& query, const Graph& data,
                      uint64_t& count, StarCountStats& stats) {
    StarPlan plan;
    if (!recognize(query,plan)) return false;
    stats = {};
    stats.used = true;
    stats.incoming_leaves = plan.incoming;
    stats.outgoing_leaves = plan.outgoing;
    stats.mutual_leaves = plan.mutual;
    count = 0;
    const uint32_t n = data.getVerticesCount();
    const bool need_in = plan.incoming || plan.mutual;
    const bool need_out = plan.outgoing || plan.mutual;
    const bool need_mutual = plan.mutual || (plan.incoming && plan.outgoing);
    const bool all_leaves = data.getLabelsFrequency(plan.leaf_label) == n;
    const bool all_centers = data.getLabelsFrequency(plan.center_label) == n;
    const auto start = std::chrono::steady_clock::now();
    // O(V) degree counters, not O(E) incoming adjacency. Each counter fits in
    // uint32 because a simple graph has at most V-1 distinct non-self neighbors.
    std::vector<uint32_t> incoming;
    if (need_in) {
        incoming.assign(n,0);
        stats.counter_peak_bytes = incoming.capacity() * sizeof(uint32_t);
        for (Vertex u = 0; u < n; ++u) {
            if (!all_leaves && data.getVertexLabel(u) != plan.leaf_label) continue;
            uint32_t size = 0;
            const Vertex* row = data.getOutgoingNeighbors(u,size);
            for (uint32_t i = 0; i < size; ++i) {
                ++stats.incoming_arc_visits;
                Vertex v = row[i];
                if (u != v && (all_centers || data.getVertexLabel(v) == plan.center_label)) ++incoming[v];
            }
        }
    }
    const auto prepared = std::chrono::steady_clock::now();
    stats.preparation_seconds = std::chrono::duration<double>(prepared-start).count();
    for (Vertex center = 0; center < n; ++center) {
        if (!all_centers && data.getVertexLabel(center) != plan.center_label) continue;
        ++stats.centers;
        uint64_t in = need_in ? incoming[center] : 0, out = 0, mutual = 0;
        if (in < uint64_t(plan.incoming) + plan.mutual) continue;
        if (need_out || need_mutual) {
            uint32_t size = 0;
            const Vertex* row = data.getOutgoingNeighbors(center,size);
            if (all_leaves && !need_mutual) {
                out = size - (size && std::binary_search(row,row+size,center) ? 1 : 0);
            } else {
                for (uint32_t i = 0; i < size; ++i) {
                    ++stats.outgoing_arc_visits;
                    Vertex v = row[i];
                    if (v == center || (!all_leaves && data.getVertexLabel(v) != plan.leaf_label)) continue;
                    ++out;
                    if (need_mutual) {
                        ++stats.reciprocal_checks;
                        if (data.checkEdgeExistence(v,center)) ++mutual;
                    }
                }
            }
        }
        uint64_t ways = oneCenter(in,out,mutual,plan);
        if (ways) ++stats.nonzero_centers;
        addMatchCount(count,ways);
    }
    stats.counting_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-prepared).count();
    return true;
}
