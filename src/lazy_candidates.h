#pragma once
#include "../graph/graph.h"
#include <limits>

struct CandidateView {
    const Vertex* values = nullptr;
    uint32_t count = 0;
    bool exact = true;
};

// On-demand structural candidates. Injectivity is checked by DFS, never cached.
class LazyCandidates {
    struct Key {
        Label label = 0;
        std::vector<std::pair<Vertex, uint8_t>> bindings;
        bool operator==(const Key& other) const {
            return label == other.label && bindings == other.bindings;
        }
    };
    struct Frame {
        Key probe, cached_key;
        bool cached = false, active = false;
        CandidateView cached_view, active_view;
        std::vector<Vertex> storage;
        std::vector<CandidateView> operands;
        std::vector<std::shared_ptr<const std::vector<Vertex>>> pins;
    };
    Graph* data_;
    const Graph* query_;
    std::vector<Vertex> order_;
    std::vector<std::vector<std::pair<uint32_t, uint8_t>>> dependencies_;
    std::vector<Frame> frames_;
    std::vector<Vertex> scratch_;
    uint64_t buffer_bytes_ = 0;
    bool smallest_first_;
    uint64_t frame_limit_;
    bool share_ancestors_;
    void resizeBuffer(std::vector<Vertex>& buffer, size_t size);
public:
    uint64_t computations = 0, cache_hits = 0, shared_hits = 0, intersections = 0;
    uint64_t peak_buffer_bytes = 0;
    uint64_t scan_fallbacks = 0;
    std::vector<uint64_t> computations_by_depth, cache_hits_by_depth;
    LazyCandidates(const Graph* query, Graph* data, const std::vector<Vertex>& order,
                   bool smallest_first = true,
                   uint64_t workspace_bytes = std::numeric_limits<uint64_t>::max());
    // For lookahead, only depths <= bound_depth have valid bindings.
    CandidateView prepare(uint32_t depth, const std::vector<Vertex>& embedding,
                          uint32_t bound_depth = std::numeric_limits<uint32_t>::max());
    bool accepts(uint32_t depth, Vertex value, const std::vector<Vertex>& embedding,
                 uint32_t bound_depth = std::numeric_limits<uint32_t>::max()) const;
    void releaseAll() { for (auto& frame : frames_) frame.active = false; }
    void release(uint32_t depth) { frames_[depth].active = false; }
};
