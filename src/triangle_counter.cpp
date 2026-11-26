#include "triangle_counter.h"
#include "checked_count.h"
#include <chrono>

namespace {
bool recognize(const Graph& query) {
    if (query.getVerticesCount() != 3) return false;
    const Label label = query.getVertexLabel(0);
    for (Vertex u = 0; u < 3; ++u) {
        if (query.getVertexLabel(u) != label || query.checkEdgeExistence(u,u)) return false;
        for (Vertex v = 0; v < 3; ++v)
            if (u != v && !query.checkEdgeExistence(u,v)) return false;
    }
    return true;
}

// Sorted intersections without an output allocation. For unbalanced rows,
// advance by binary search in the larger row instead of scanning a hub's row.
template<class Visitor>
void visitCommon(const Vertex* left, uint32_t nl, const Vertex* right, uint32_t nr,
                 const Visitor& visitor) {
    if (!nl || !nr) return;
    if (nl > nr) { std::swap(left,right); std::swap(nl,nr); }
    const Vertex* end_left = left + nl;
    const Vertex* end_right = right + nr;
    if (uint64_t(nl) * 8 < nr) {
        for (; left != end_left && right != end_right; ++left) {
            right = std::lower_bound(right,end_right,*left);
            if (right == end_right) break;
            if (*left == *right) { visitor(*left); ++right; }
        }
    } else {
        while (left != end_left && right != end_right) {
            if (*left < *right) ++left;
            else if (*right < *left) ++right;
            else { visitor(*left); ++left; ++right; }
        }
    }
}
}

bool countReciprocalTriangles(const Graph& query, const Graph& data,
                              uint64_t workspace_bytes, uint64_t& count,
                              TriangleCountStats& stats) {
    if (!recognize(query)) return false;
    stats = {};
    stats.used = true;
    count = 0;
    const auto start = std::chrono::steady_clock::now();
    const uint32_t n = data.getVerticesCount();
    const Label label = query.getVertexLabel(0);
    const bool uniform = data.getLabelsFrequency(label) == n;
    // Degree/ID is a total order. Only the minimum-ranked vertex of a
    // reciprocal triangle may serve as its root, so none is counted twice.
    auto later = [&](Vertex root, uint32_t degree, Vertex v) {
        uint32_t other = data.getVertexDegree(v);
        return degree < other || (degree == other && root < v);
    };
    auto reciprocal = [&](Vertex u, Vertex v) {
        ++stats.reciprocal_checks;
        return data.checkEdgeExistence(u,v);
    };
    auto found = [&] {
        addMatchCount(count,6);
        ++stats.unique_triangles;
    };
    // vector growth can approach twice its live size; charge this headroom.
    const uint64_t forward_limit = workspace_bytes / (2 * sizeof(Vertex));
    std::vector<Vertex> forward;
    for (Vertex u = 0; u < n; ++u) {
        if (!uniform && data.getVertexLabel(u) != label) continue;
        ++stats.roots;
        uint32_t size = 0;
        const Vertex* row = data.getOutgoingNeighbors(u,size);
        if (size < 2) continue;
        const uint32_t degree = data.getVertexDegree(u);
        bool buffered = forward_limit != 0;
        forward.clear();
        if (buffered) {
            for (uint32_t i = 0; i < size; ++i) {
                ++stats.outgoing_arc_visits;
                Vertex v = row[i];
                if (v == u || (!uniform && data.getVertexLabel(v) != label) ||
                    !later(u,degree,v) || !reciprocal(v,u)) continue;
                if (forward.size() >= forward_limit) { buffered = false; break; }
                forward.push_back(v);
                stats.peak_workspace_bytes = std::max<uint64_t>(stats.peak_workspace_bytes,
                    forward.capacity() * sizeof(Vertex));
            }
        }
        if (buffered) {
            stats.oriented_edges += forward.size();
            // Both endpoints in this row already have reciprocal edges to u.
            // ID order within the row visits each pair {v,w} once.
            for (size_t i = 0; i + 1 < forward.size(); ++i) {
                Vertex v = forward[i];
                uint32_t other_size = 0;
                const Vertex* other = data.getOutgoingNeighbors(v,other_size);
                if (!other_size) continue;
                ++stats.intersections;
                visitCommon(forward.data()+i+1,uint32_t(forward.size()-i-1),other,other_size,
                    [&](Vertex w) { if (reciprocal(w,v)) found(); });
            }
        } else {
            // Budget-zero/oversized-row fallback: stream raw outgoing-row
            // intersections and validate both reverse edges for each common w.
            // This never falls back to all-vertex combination enumeration.
            ++stats.streamed_roots;
            for (uint32_t i = 0; i + 1 < size; ++i) {
                ++stats.outgoing_arc_visits;
                Vertex v = row[i];
                if (v == u || (!uniform && data.getVertexLabel(v) != label) ||
                    !later(u,degree,v) || !reciprocal(v,u)) continue;
                ++stats.oriented_edges;
                uint32_t other_size = 0;
                const Vertex* other = data.getOutgoingNeighbors(v,other_size);
                if (!other_size) continue;
                ++stats.intersections;
                visitCommon(row+i+1,size-i-1,other,other_size,[&](Vertex w) {
                    if (w == u || w == v || (!uniform && data.getVertexLabel(w) != label) ||
                        !later(u,degree,w)) return;
                    if (reciprocal(w,u) && reciprocal(w,v)) found();
                });
            }
        }
    }
    stats.counting_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    return true;
}
