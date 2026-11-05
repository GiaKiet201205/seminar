#include "successor_equivalent_cache.h"
#include <algorithm>

bool SuccessorEquivalentCache::sameSuccessors(uint32_t left, uint32_t right, uint32_t end) const {
    Vertex u = order_[left], v = order_[right];
    if (query_->getVertexLabel(u) != query_->getVertexLabel(v)) return false;
    for (uint32_t depth = end + 1; depth < order_.size(); ++depth) {
        Vertex w = order_[depth];
        if (query_->checkEdgeExistence(u, w) != query_->checkEdgeExistence(v, w) ||
            query_->checkEdgeExistence(w, u) != query_->checkEdgeExistence(w, v)) return false;
    }
    return true;
}

SuccessorEquivalentCache::SuccessorEquivalentCache(const std::vector<Vertex>& order,
        const Graph* query, const Graph* data, bool enabled) : query_(query), data_(data), order_(order),
        end_index_(order.size(), -1) {
    static_assert(SUCCESSOR_EQUIVALENCE_MAX_GROUP_SIZE >= 2 && SUCCESSOR_EQUIVALENCE_MAX_GROUP_SIZE <= 8,
                  "Successor-equivalent groups must contain 2..8 vertices");
    if (!enabled) return;
    // Disjoint spans avoid interactions between different equivalence zones.
    // Keep at least one suffix vertex so compression can skip actual search.
    for (int end = int(order.size()) - 2; end >= 2;) {
        Zone zone;
        zone.end = end;
        zone.depths.push_back(end);
        for (int upper = end - 1; upper >= 1; --upper) {
            if (zone.depths.size() < SUCCESSOR_EQUIVALENCE_MAX_GROUP_SIZE && sameSuccessors(upper, end, end))
                zone.depths.push_back(upper);
        }
        if (zone.depths.size() < 2) { --end; continue; }
        std::sort(zone.depths.begin(), zone.depths.end());
        std::vector<bool> member(order.size(), false);
        for (uint32_t depth : zone.depths) member[depth] = true;
        // Validate all directed prefix constraints that can change under a swap,
        // including self-loops and arcs between members of the group.
        for (uint32_t u = 1; u <= zone.end; ++u)
            for (uint32_t v = 1; v <= zone.end; ++v)
                if ((member[u] || member[v]) && query_->checkEdgeExistence(order[u], order[v]))
                    zone.constraints.emplace_back(u, v);
        end = zone.depths.front() - 1;
        zones_.push_back(std::move(zone));
    }
    std::reverse(zones_.begin(), zones_.end());
    for (size_t i = 0; i < zones_.size(); ++i) end_index_[zones_[i].end] = i;
}

uint32_t SuccessorEquivalentCache::compressedVertices() const {
    uint32_t count = 0;
    for (const auto& zone : zones_) count += zone.depths.size();
    return count;
}

bool SuccessorEquivalentCache::validPrefix(const Zone& zone, const std::vector<Vertex>& mapping) const {
    for (const auto& arc : zone.constraints)
        if (!data_->checkEdgeExistence(mapping[arc.first], mapping[arc.second])) return false;
    return true;
}

bool SuccessorEquivalentCache::isCanonical(uint32_t depth, const std::vector<Vertex>& mapping) {
    if (end_index_[depth] < 0) return true;
    const Zone& zone = zones_[end_index_[depth]];
    std::vector<Vertex> values;
    for (uint32_t d : zone.depths) values.push_back(mapping[d]);
    std::sort(values.begin(), values.end());
    std::vector<Vertex> trial = mapping;
    do {
        for (size_t i = 0; i < values.size(); ++i) trial[zone.depths[i]] = values[i];
        if (validPrefix(zone, trial)) {
            for (uint32_t d : zone.depths) {
                if (trial[d] != mapping[d]) { ++pruned_prefixes; return false; }
            }
            return true;
        }
    } while (std::next_permutation(values.begin(), values.end()));
    return true; // conservative fallback if no valid representative exists
}

bool SuccessorEquivalentCache::expand(const std::vector<Vertex>& mapping,
        const std::function<bool(const std::vector<Vertex>&)>& visitor,
        const std::function<bool()>& cancelled) {
    if (zones_.empty()) return visitor(mapping);
    std::vector<Vertex> trial = mapping;
    std::function<bool(size_t)> visit = [&](size_t index) {
        if (cancelled()) return false;
        if (index == zones_.size()) {
            if (trial != mapping) ++expanded_matches;
            return visitor(trial);
        }
        const Zone& zone = zones_[index];
        std::vector<Vertex> saved, values;
        for (uint32_t depth : zone.depths) saved.push_back(trial[depth]);
        values = saved;
        std::sort(values.begin(), values.end());
        do {
            if (cancelled()) return false;
            for (size_t i = 0; i < values.size(); ++i) trial[zone.depths[i]] = values[i];
            if (validPrefix(zone, trial) && !visit(index + 1)) return false;
        } while (std::next_permutation(values.begin(), values.end()));
        for (size_t i = 0; i < saved.size(); ++i) trial[zone.depths[i]] = saved[i];
        return true;
    };
    return visit(0);
}
