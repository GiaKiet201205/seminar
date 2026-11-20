#pragma once
#include "../graph/graph.h"
#include <functional>
#include <memory>

// Directed successor equivalence collapses prefix permutations with identical
// constraints on the unmatched suffix. Export reconstructs every valid mapping.
class SuccessorEquivalentCache {
    struct Zone {
        uint32_t end;
        bool symmetric = false;
        std::vector<uint32_t> depths;
        std::vector<std::pair<uint32_t, uint32_t>> constraints;
    };
    const Graph* query_;
    const Graph* data_;
    std::vector<Vertex> order_;
    std::shared_ptr<const std::vector<Zone>> zones_;
    std::vector<int> symmetric_zone_;
    std::vector<int> end_index_;
    std::vector<uint32_t> block_ends_;
    bool sameSuccessors(uint32_t left, uint32_t right, uint32_t end) const;
    bool validPrefix(const Zone& zone, const std::vector<Vertex>& mapping) const;
public:
    uint64_t pruned_prefixes = 0;
    uint64_t expanded_matches = 0;
    SuccessorEquivalentCache(const std::vector<Vertex>& order, const Graph* query,
                            const Graph* data, bool enabled, bool compress_twins = false);
    static bool twins(const Graph* query, Vertex u, Vertex v);
    static void groupTwins(const Graph* query, std::vector<Vertex>& order);
    uint32_t blockEnd(uint32_t depth) const;
    uint32_t groupCount() const { return zones_->size(); }
    uint32_t compressedVertices() const;
    bool isCanonical(uint32_t depth, const std::vector<Vertex>& mapping);
    // Returns false when the visitor or cancellation callback requests a stop.
    bool expand(const std::vector<Vertex>& mapping,
                const std::function<bool(const std::vector<Vertex>&)>& visitor,
                const std::function<bool()>& cancelled);
};
