#pragma once
#include <unordered_map>
#include <iostream>
#include <vector>
#include <list>
#include <memory>
#include <mutex>
#include <algorithm>
#include "../utility/sparsepp/spp.h"
#include "../configuration/config.h"


using spp::sparse_hash_map;
class Graph {
private:
    bool enable_label_offset_;
    bool enable_edge_index_;

    uint32_t vertices_count_;
    uint32_t edges_count_;
    uint32_t labels_count_;
    uint32_t max_degree_;
    uint32_t max_label_frequency_;

    uint32_t* offsets_;
    Vertex * neighbors_;
    Label* labels_;

    // Directed arcs, separate from the simple undirected planning topology.
    std::vector<std::vector<Vertex>> outgoing_;
    std::vector<uint32_t> outgoing_offsets_;
    std::vector<Vertex> outgoing_neighbors_;
    void* mapped_file_ = nullptr;
    size_t mapped_bytes_ = 0;
    const Vertex* mapped_outgoing_ = nullptr;
    bool mapped_topology_ = false;
    struct CachedRow { Vertex id; std::shared_ptr<const std::vector<Vertex>> values; };
    mutable std::mutex pool_mutex_;
    mutable std::list<CachedRow> pool_lru_;
    mutable std::unordered_map<Vertex, std::list<CachedRow>::iterator> pool_index_;
    uint64_t pool_budget_ = 0;
    mutable uint64_t pool_bytes_ = 0, pool_peak_ = 0, pool_hits_ = 0, pool_misses_ = 0, pool_evictions_ = 0;
    void releaseMapping();
    const Vertex* outgoingData() const {
        return mapped_outgoing_ ? mapped_outgoing_ : outgoing_neighbors_.data();
    }
    std::vector<uint32_t> incoming_offsets_;
    std::vector<Vertex> incoming_neighbors_;
    bool scan_incoming_ = false;
    std::vector<uint64_t> original_ids_;
    std::string input_format_ = "graph";
    uint32_t* reverse_index_offsets_;
    uint32_t* reverse_index_;

    int* core_table_;
    uint32_t core_length_;

    std::unordered_map<Label, uint32_t> labels_frequency_;
    sparse_hash_map<uint64_t, std::vector<edge>* >* edge_index_;

    uint32_t* labels_offsets_;
    sparse_hash_map<uint32_t, uint32_t>* nlf_;

private:
    void BuildReverseIndex();
    void BuildTopologyAndIndexes();

    void BuildNLF();
    void BuildLabelOffset();

public:
    Graph(const bool enable_label_offset, const bool enable_edge_index = true) {
        enable_label_offset_ = enable_label_offset;
        enable_edge_index_ = enable_edge_index;

        vertices_count_ = 0;
        edges_count_ = 0;
        labels_count_ = 0;
        max_degree_ = 0;
        max_label_frequency_ = 0;
        core_length_ = 0;

        offsets_ = NULL;
        neighbors_ = NULL;
        labels_ = NULL;
        reverse_index_offsets_ = NULL;
        reverse_index_ = NULL;
        core_table_ = NULL;
        labels_frequency_.clear();
        edge_index_ = NULL;
        labels_offsets_ = NULL;
        nlf_ = NULL;
    }

    ~Graph() {
        delete[] offsets_;
        if (!mapped_topology_) delete[] neighbors_;
        delete[] labels_;
        delete[] reverse_index_offsets_;
        delete[] reverse_index_;
        delete[] core_table_;
        if (edge_index_) {
            for (const auto& entry : *edge_index_) delete entry.second;
        }
        delete edge_index_;
        delete[] labels_offsets_;
        delete[] nlf_;
        releaseMapping();
    }

public:
    // Configure before starting workers. Pinned rows cannot be evicted.
    void setCSRBufferBytes(uint64_t bytes);
    std::shared_ptr<const std::vector<Vertex>> pinOutgoing(Vertex id) const;
    struct BufferStats { uint64_t bytes, peak, hits, misses, evictions; };
    BufferStats csrBufferStats() const {
        std::lock_guard<std::mutex> lock(pool_mutex_);
        return {pool_bytes_, pool_peak_, pool_hits_, pool_misses_, pool_evictions_};
    }
    void loadGraphFromFile(const std::string& file_path);
    void loadBinaryCSR(const std::string& file_path, bool mapped = false);
    void storeBinaryCSR(const std::string& file_path) const;
    void loadDefaultQuery();
    uint64_t getOriginalVertexId(Vertex id) const {
        return original_ids_.empty() ? id : original_ids_[id];
    }
    const std::string& getInputFormat() const { return input_format_; }
    void buildIncomingIndex();
    void useIncomingScan(bool enabled) { scan_incoming_ = enabled; }
    bool incomingIsScan() const { return scan_incoming_; }
    const void* mappedAddress() const { return mapped_file_; }
    uint64_t mappedFileBytes() const { return mapped_bytes_; }
    // Explicit array payload estimate only, excluding mmap residency, hash-map
    // nodes, pool allocations and allocator metadata. Never interpret as RSS.
    uint64_t ownedGraphArrayBytes() const {
        return uint64_t(vertices_count_) * (sizeof(Label) + sizeof(Vertex)) +
               uint64_t(vertices_count_ + 1) * sizeof(uint32_t) * 2 +
               uint64_t(labels_count_ + 1) * sizeof(uint32_t) +
               original_ids_.capacity() * sizeof(uint64_t) +
               outgoing_neighbors_.capacity() * sizeof(Vertex) +
               (core_table_ ? uint64_t(vertices_count_) * sizeof(int) : 0) +
               (labels_offsets_ ? (uint64_t(vertices_count_) * labels_count_ + 1) * sizeof(uint32_t) : 0) +
               (mapped_topology_ ? 0 : uint64_t(offsets_[vertices_count_]) * sizeof(Vertex)) +
               incoming_offsets_.capacity() * sizeof(uint32_t) + incoming_neighbors_.capacity() * sizeof(Vertex);
    }
    uint64_t incomingIndexBytes() const {
        return incoming_offsets_.capacity() * sizeof(uint32_t) + incoming_neighbors_.capacity() * sizeof(Vertex);
    }
    bool hasEdgeIndex() const { return edge_index_ != nullptr; }
    const Vertex* getOutgoingNeighbors(Vertex id, uint32_t& count) const {
        count = outgoing_offsets_[id + 1] - outgoing_offsets_[id];
        return count ? outgoingData() + outgoing_offsets_[id] : nullptr;
    }
    const Vertex* getIncomingNeighbors(Vertex id, uint32_t& count) const {
        if (scan_incoming_) return getVertexNeighbors(id, count);
        count = incoming_offsets_[id + 1] - incoming_offsets_[id];
        return count ? incoming_neighbors_.data() + incoming_offsets_[id] : nullptr;
    }
    void loadGraphFromFileCompressed(const std::string& degree_path, const std::string& edge_path,
                                     const std::string& label_path);
    void storeComparessedGraph(const std::string& degree_path, const std::string& edge_path,
                               const std::string& label_path);
    void printGraphMetaData();
public:
    const uint32_t getLabelsCount() const {
        return labels_count_;
    }

    const uint32_t getVerticesCount() const {
        return vertices_count_;
    }

    const uint32_t getEdgesCount() const {
        return edges_count_;
    }

    const uint32_t getGraphMaxDegree() const {
        return max_degree_;
    }

    const uint32_t getGraphMaxLabelFrequency() const {
        return max_label_frequency_;
    }

    // Distinct weak neighbors, used by the planning and pruning algorithms.
    const uint32_t getVertexDegree(const Vertex id) const {
        return offsets_[id + 1] - offsets_[id];
    }

    const uint32_t getLabelsFrequency(const Label label) const {
        return labels_frequency_.find(label) == labels_frequency_.end() ? 0 : labels_frequency_.at(label);
    }

    const uint32_t getCoreValue(const Vertex id) const {
        return core_table_[id];
    }

    const uint32_t get2CoreSize() const {
        return core_length_;
    }
    const Label getVertexLabel(const Vertex id) const {
        return labels_[id];
    }

    // Weak neighbors (incoming union outgoing); arc checks use checkEdgeExistence.
    const Vertex * getVertexNeighbors(const Vertex id, uint32_t& count) const {
        count = offsets_[id + 1] - offsets_[id];
        return neighbors_ + offsets_[id];
    }

    const sparse_hash_map<uint64_t, std::vector<edge>*>* getEdgeIndex() const {
        return edge_index_;
    }

    const uint32_t * getVerticesByLabel(const Label id, uint32_t& count) const {
        count = reverse_index_offsets_[id + 1] - reverse_index_offsets_[id];
        return reverse_index_ + reverse_index_offsets_[id];
    }

    const Vertex * getNeighborsByLabel(const Vertex id, const Label label, uint32_t& count) const {
        uint32_t offset = id * labels_count_ + label;
        count = labels_offsets_[offset + 1] - labels_offsets_[offset];
        return neighbors_ + labels_offsets_[offset];
    }

    const sparse_hash_map<uint32_t, uint32_t>* getVertexNLF(const Vertex id) const {
        return nlf_ + id;
    }

    // True only for the arc u -> v. Vertex IDs are never swapped.
    bool checkEdgeExistence(Vertex u, Vertex v) const {
        if (outgoing_offsets_[u] == outgoing_offsets_[u + 1]) return false;
        auto pinned = pinOutgoing(u);
        const Vertex* row = pinned ? pinned->data() : outgoingData() + outgoing_offsets_[u];
        return std::binary_search(row, row + outgoing_offsets_[u + 1] - outgoing_offsets_[u], v);
    }

    bool checkEdgeExistence(Vertex u, Vertex v, Label u_label) const {
        return getVertexLabel(u) == u_label && checkEdgeExistence(u, v);
    }

    // Weak adjacency is used only for planning, core decomposition and joins.
    bool checkAdjacency(Vertex u, Vertex v) const {
        uint32_t count;
        const Vertex* neighbors = getVertexNeighbors(u, count);
        return std::binary_search(neighbors, neighbors + count, v);
    }

    uint32_t getTopologyEdgesCount() const {
        return offsets_[vertices_count_] / 2;
    }

    void buildCoreTable();

    void buildEdgeIndex();
};

