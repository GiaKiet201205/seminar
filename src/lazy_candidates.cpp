#include "lazy_candidates.h"
#include "../utility/computesetintersection.h"
#include <algorithm>

LazyCandidates::LazyCandidates(const Graph* query, Graph* data, const std::vector<Vertex>& order,
                               bool smallest_first) : data_(data), query_(query), order_(order),
    dependencies_(order.size()), frames_(order.size()), smallest_first_(smallest_first) {
    bool incoming_needed = false;
    for (uint32_t depth = 1; depth < order.size(); ++depth) {
        auto& frame = frames_[depth];
        frame.probe.label = query_->getVertexLabel(order[depth]);
        for (uint32_t previous = 1; previous < depth; ++previous) {
            uint8_t mask = (query_->checkEdgeExistence(order[previous], order[depth]) ? 1 : 0) |
                           (query_->checkEdgeExistence(order[depth], order[previous]) ? 2 : 0);
            if (mask) dependencies_[depth].emplace_back(previous, mask);
            incoming_needed |= bool(mask & 2);
        }
        size_t count = dependencies_[depth].size();
        frame.probe.bindings.reserve(count);
        frame.cached_key.bindings.reserve(count);
        frame.operands.reserve(count * 2 + 1);
    }
    if (incoming_needed) data_->buildIncomingIndex();
}

void LazyCandidates::resizeBuffer(std::vector<Vertex>& buffer, size_t size) {
    size_t previous = buffer.capacity();
    buffer.resize(size);
    buffer_bytes_ += (buffer.capacity() - previous) * sizeof(Vertex);
    peak_buffer_bytes = std::max(peak_buffer_bytes, buffer_bytes_);
}

CandidateView LazyCandidates::prepare(uint32_t depth, const std::vector<Vertex>& embedding) {
    Frame& frame = frames_[depth];
    frame.active = true;
    auto& key = frame.probe;
    key.bindings.clear();
    for (const auto& dependency : dependencies_[depth])
        key.bindings.emplace_back(embedding[dependency.first], dependency.second);
    std::sort(key.bindings.begin(), key.bindings.end());
    // Repeated mapped vertices are possible in homomorphism mode. Merge their roles.
    size_t unique = 0;
    for (auto binding : key.bindings) {
        if (unique && key.bindings[unique - 1].first == binding.first)
            key.bindings[unique - 1].second |= binding.second;
        else key.bindings[unique++] = binding;
    }
    key.bindings.resize(unique);
    if (frame.cached && frame.cached_key == key) {
        ++cache_hits;
        return frame.active_view = frame.cached_view;
    }
    // Borrow only from live ancestors. No borrowed mutable view survives a DFS call.
    for (uint32_t previous = depth - 1; previous > 0; --previous) {
        const Frame& ancestor = frames_[previous];
        if (ancestor.active && ancestor.probe == key) {
            ++cache_hits;
            ++shared_hits;
            return frame.active_view = ancestor.active_view;
        }
    }
    ++computations;
    auto& operands = frame.operands;
    operands.clear();
    uint32_t label_count = 0;
    const Vertex* by_label = nullptr;
    if (key.label < data_->getLabelsCount()) by_label = data_->getVerticesByLabel(key.label, label_count);
    // A uniform-label graph does not need a redundant intersection with all V(G).
    if (dependencies_[depth].empty() || label_count != data_->getVerticesCount())
        operands.push_back({by_label, label_count});
    for (const auto& dependency : dependencies_[depth]) {
        Vertex parent = embedding[dependency.first];
        uint32_t count;
        if (dependency.second & 1) {
            const Vertex* values = data_->getOutgoingNeighbors(parent, count);
            operands.push_back({values, count});
        }
        if (dependency.second & 2) {
            const Vertex* values = data_->getIncomingNeighbors(parent, count);
            operands.push_back({values, count});
        }
    }
    if (smallest_first_)
        std::stable_sort(operands.begin(), operands.end(), [](CandidateView a, CandidateView b) {
            return a.count < b.count;
        });
    CandidateView result = operands.empty() ? CandidateView{} : operands.front();
    bool stored = false;
    for (size_t i = 1; i < operands.size() && result.count; ++i) {
        CandidateView other = operands[i];
        if (other.values == result.values && other.count == result.count) continue;
        auto& output = stored ? scratch_ : frame.storage;
        resizeBuffer(output, std::min(result.count, other.count));
        uint32_t count = 0;
        if (!output.empty()) {
            ComputeSetIntersection::ComputeCandidates(result.values, result.count, other.values,
                                                      other.count, output.data(), count);
            ++intersections;
        }
        if (stored) frame.storage.swap(scratch_);
        result = {frame.storage.data(), count};
        stored = true;
    }
    frame.cached = true;
    frame.cached_key = key;
    frame.cached_view = result;
    return frame.active_view = result;
}
