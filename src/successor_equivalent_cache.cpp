#include "successor_equivalent_cache.h"
#include <algorithm>

// A transposition must preserve every directed arc, including loops.
bool SuccessorEquivalentCache::twins(const Graph* query, Vertex u, Vertex v) {
    if (query->getVertexLabel(u) != query->getVertexLabel(v) ||
        query->checkEdgeExistence(u,u) != query->checkEdgeExistence(v,v) ||
        query->checkEdgeExistence(u,v) != query->checkEdgeExistence(v,u)) return false;
    for (Vertex w = 0; w < query->getVerticesCount(); ++w) {
        if (w == u || w == v) continue;
        if (query->checkEdgeExistence(u,w) != query->checkEdgeExistence(v,w) ||
            query->checkEdgeExistence(w,u) != query->checkEdgeExistence(w,v)) return false;
    }
    return true;
}

void SuccessorEquivalentCache::groupTwins(const Graph* query, std::vector<Vertex>& order) {
    std::vector<Vertex> grouped(1,0);
    std::vector<bool> taken(order.size(),false);
    for (size_t a = 1; a < order.size(); ++a) {
        if (taken[a]) continue;
        grouped.push_back(order[a]); taken[a] = true;
        for (size_t b = a + 1; b < order.size(); ++b)
            if (!taken[b] && twins(query,order[a],order[b])) {
                grouped.push_back(order[b]); taken[b] = true;
            }
    }
    order.swap(grouped);
}

uint32_t SuccessorEquivalentCache::blockEnd(uint32_t depth) const {
    return block_ends_[depth];
}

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
        const Graph* query, const Graph* data, bool enabled, bool compress_twins) : query_(query), data_(data), order_(order),
        end_index_(order.size(), -1) {
    auto zones = std::make_shared<std::vector<Zone>>();
    zones_ = zones;
    symmetric_zone_.assign(order.size(), -1);
    block_ends_.resize(order.size());
    for (uint32_t d = 0; d < order.size(); ++d) block_ends_[d] = d;

    if (!enabled) return;
    // Full twin classes have streamed subset domains and no factorial prefix work.
    std::vector<bool> reserved(order.size(), false);
    for (uint32_t d = 1; compress_twins && d < order.size();) {
        Zone zone; zone.depths.push_back(d);
        uint32_t e = d + 1;
        while (e < order.size() && twins(query,order[d],order[e])) zone.depths.push_back(e++);
        if (zone.depths.size() > 1) {
            zone.end = e - 1;
            block_ends_[d] = zone.end;
            for (uint32_t member : zone.depths) reserved[member] = true;
            zones->push_back(std::move(zone));
        }
        d = e;
    }
    // Disjoint spans avoid interactions between different equivalence zones.
    // Keep at least one suffix vertex so compression can skip actual search.
    for (int end = int(order.size()) - 2; end >= 2;) {
        if (reserved[end]) { --end; continue; }
        Zone zone;
        zone.end = end;
        zone.depths.push_back(end);
        for (int upper = end - 1; upper >= 1; --upper) {
            if (reserved[upper]) break;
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
        zones->push_back(std::move(zone));
    }
    std::sort(zones->begin(), zones->end(), [](const Zone& a, const Zone& b) { return a.end < b.end; });
    for (size_t i = 0; i < zones->size(); ++i) {
        Zone& zone = (*zones)[i];
        end_index_[zone.end] = i;
        zone.symmetric = true;
        // Transpositions generate all permutations. Only globally symmetric
        // roles can impose sorted bindings before the zone is fully assigned.
        for (size_t a = 0; !reserved[zone.depths.front()] && a < zone.depths.size() && zone.symmetric; ++a)
            for (size_t b = a + 1; b < zone.depths.size() && zone.symmetric; ++b) {
                auto swapped = [&](uint32_t d) {
                    return d == zone.depths[a] ? zone.depths[b] : d == zone.depths[b] ? zone.depths[a] : d;
                };
                for (uint32_t u = 1; u <= zone.end && zone.symmetric; ++u)
                    for (uint32_t v = 1; v <= zone.end; ++v)
                        if (query_->checkEdgeExistence(order_[u], order_[v]) !=
                            query_->checkEdgeExistence(order_[swapped(u)], order_[swapped(v)])) {
                            zone.symmetric = false; break;
                        }
            }
        if (zone.symmetric) for (uint32_t d : zone.depths) symmetric_zone_[d] = i;
    }
}

uint32_t SuccessorEquivalentCache::compressedVertices() const {
    uint32_t count = 0;
    for (const auto& zone : *zones_) count += zone.depths.size();
    return count;
}

bool SuccessorEquivalentCache::validPrefix(const Zone& zone, const std::vector<Vertex>& mapping) const {
    for (const auto& arc : zone.constraints)
        if (!data_->checkEdgeExistence(mapping[arc.first], mapping[arc.second])) return false;
    return true;
}

bool SuccessorEquivalentCache::isCanonical(uint32_t depth, const std::vector<Vertex>& mapping) {
    if (symmetric_zone_[depth] >= 0) {
        const Zone& zone = (*zones_)[symmetric_zone_[depth]];
        for (uint32_t previous : zone.depths) {
            if (previous >= depth) break;
            if (mapping[previous] > mapping[depth]) { ++pruned_prefixes; return false; }
        }
        return true;
    }
    if (end_index_[depth] < 0) return true;
    const Zone& zone = (*zones_)[end_index_[depth]];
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
    if (zones_->empty()) return visitor(mapping);
    std::vector<Vertex> trial = mapping;
    std::function<bool(size_t)> visit = [&](size_t index) {
        if (cancelled()) return false;
        if (index == zones_->size()) {
            if (trial != mapping) ++expanded_matches;
            return visitor(trial);
        }
        const Zone& zone = (*zones_)[index];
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
