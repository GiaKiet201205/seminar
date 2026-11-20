#include "graph.h"
#include <fstream>
#include <vector>
#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <charconv>
#include <cctype>
#include <limits>
#include <filesystem>
#include <cstring>
#include <zlib.h>
#include "../utility/graphoperations.h"

void Graph::BuildReverseIndex() {
    reverse_index_ = new uint32_t[vertices_count_];
    reverse_index_offsets_= new uint32_t[labels_count_ + 1];
    reverse_index_offsets_[0] = 0;

    uint32_t total = 0;
    for (uint32_t i = 0; i < labels_count_; ++i) {
        reverse_index_offsets_[i + 1] = total;
        total += labels_frequency_[i];
    }

    for (uint32_t i = 0; i < vertices_count_; ++i) {
        Label label = labels_[i];
        reverse_index_[reverse_index_offsets_[label + 1]++] = i;
    }
}

void Graph::BuildNLF() {
    nlf_ = new sparse_hash_map<uint32_t, uint32_t>[vertices_count_];
    for (uint32_t i = 0; i < vertices_count_; ++i) {
        uint32_t count;
        const Vertex * neighbors = getVertexNeighbors(i, count);

        for (uint32_t j = 0; j < count; ++j) {
            Vertex u = neighbors[j];
            Label label = getVertexLabel(u);
            nlf_[i][label] += 1;
        }
    }
}

void Graph::BuildLabelOffset() {
    size_t labels_offset_size = (size_t)vertices_count_ * labels_count_ + 1;
    labels_offsets_ = new uint32_t[labels_offset_size];
    std::fill(labels_offsets_, labels_offsets_ + labels_offset_size, 0);

    for (uint32_t i = 0; i < vertices_count_; ++i) {
        std::sort(neighbors_ + offsets_[i], neighbors_ + offsets_[i + 1],
            [this](const Vertex u, const Vertex v) -> bool {
                return labels_[u] == labels_[v] ? u < v : labels_[u] < labels_[v];
            });
    }

    for (uint32_t i = 0; i < vertices_count_; ++i) {
        Label previous_label = 0;
        Label current_label = 0;

        labels_offset_size = i * labels_count_;
        labels_offsets_[labels_offset_size] = offsets_[i];

        for (uint32_t j = offsets_[i]; j < offsets_[i + 1]; ++j) {
            current_label = labels_[neighbors_[j]];

            if (current_label != previous_label) {
                for (uint32_t k = previous_label + 1; k <= current_label; ++k) {
                    labels_offsets_[labels_offset_size + k] = j;
                }
                previous_label = current_label;
            }
        }

        for (uint32_t l = current_label + 1; l <= labels_count_; ++l) {
            labels_offsets_[labels_offset_size + l] = offsets_[i + 1];
        }
    }
}


namespace {
class GraphLines {
    gzFile file_;
    std::string path_;
public:
    explicit GraphLines(const std::string& path) : file_(gzopen(path.c_str(), "rb")), path_(path) {
        if (!file_) throw std::runtime_error("Cannot open graph: " + path);
        gzbuffer(file_, 1024 * 1024);
    }
    ~GraphLines() { gzclose(file_); }
    bool next(std::string& line) {
        line.clear();
        char buffer[4096];
        while (true) {
            if (!gzgets(file_, buffer, sizeof(buffer))) {
                int code;
                const char* error = gzerror(file_, &code);
                if (code != Z_OK && code != Z_STREAM_END)
                    throw std::runtime_error("Cannot read " + path_ + ": " + error);
                return !line.empty();
            }
            line += buffer;
            if (!line.empty() && line.back() == '\n') return true;
        }
    }
};

void skip_space(const char*& cursor) {
    while (*cursor && std::isspace(static_cast<unsigned char>(*cursor))) ++cursor;
}

uint64_t read_number(const char*& cursor) {
    skip_space(cursor);
    const char* end = cursor;
    while (*end && !std::isspace(static_cast<unsigned char>(*end)) && *end != '#') ++end;
    uint64_t value;
    auto parsed = std::from_chars(cursor, end, value);
    if (parsed.ec != std::errc() || parsed.ptr != end)
        throw std::runtime_error("Expected a nonnegative integer");
    cursor = end;
    return value;
}

uint32_t read_u32(const char*& cursor) {
    uint64_t value = read_number(cursor);
    if (value >= std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("Graph value exceeds supported 32-bit range");
    return static_cast<uint32_t>(value);
}

void end_record(const char* cursor) {
    skip_space(cursor);
    if (*cursor && *cursor != '#') throw std::runtime_error("Unexpected extra graph columns");
}
}

void Graph::loadGraphFromFile(const std::string& file_path) {
    {
        std::ifstream probe(file_path, std::ios::binary);
        char magic[8] = {};
        probe.read(magic, sizeof(magic));
        if (std::memcmp(magic, "TRIFCSR1", 8) == 0 ||
            std::filesystem::path(file_path).extension() == ".tcsr") {
            loadBinaryCSR(file_path);
            return;
        }
    }
    GraphLines input(file_path); // zlib transparently handles plain text and gzip.
    std::string line;
    bool initialized = false, snap = false;
    uint32_t declared_edges = 0;
    uint64_t read_edges = 0, line_number = 0;
    std::vector<bool> seen;
    std::unordered_map<uint64_t, Vertex> ids;
    try {
        while (input.next(line)) {
            ++line_number;
            const char* cursor = line.c_str();
            skip_space(cursor);
            if (!*cursor || *cursor == '#') continue;
            if (!initialized) {
                initialized = true;
                snap = *cursor != 't';
                input_format_ = snap ? "snap" : "graph";
                if (!snap) {
                    ++cursor;
                    vertices_count_ = read_u32(cursor);
                    declared_edges = read_u32(cursor);
                    end_record(cursor);
                    labels_ = new Label[vertices_count_]();
                    outgoing_.resize(vertices_count_);
                    seen.resize(vertices_count_, false);
                    continue;
                }
            }
            if (snap) {
                uint64_t from = read_number(cursor), to = read_number(cursor);
                end_record(cursor);
                auto vertex_id = [&](uint64_t original) -> Vertex {
                    auto found = ids.find(original);
                    if (found != ids.end()) return found->second;
                    if (original_ids_.size() >= std::numeric_limits<Vertex>::max() - 1)
                        throw std::runtime_error("Too many graph vertices");
                    Vertex id = original_ids_.size();
                    ids.emplace(original, id);
                    original_ids_.push_back(original);
                    outgoing_.emplace_back();
                    return id;
                };
                Vertex u = vertex_id(from), v = vertex_id(to);
                outgoing_[u].push_back(v);
            } else {
                char type = *cursor++;
                if (type == 'v') {
                    Vertex id = read_u32(cursor);
                    Label label = read_u32(cursor);
                    read_u32(cursor); // Legacy degree field; derive actual degrees from arcs.
                    if (id >= vertices_count_ || seen[id]) throw std::runtime_error("Invalid vertex ID");
                    labels_[id] = label;
                    seen[id] = true;
                } else if (type == 'e') {
                    Vertex u = read_u32(cursor), v = read_u32(cursor);
                    if (u >= vertices_count_ || v >= vertices_count_)
                        throw std::runtime_error("Invalid arc endpoint");
                    outgoing_[u].push_back(v);
                } else {
                    throw std::runtime_error("Unknown graph record");
                }
                end_record(cursor);
                if (type == 'v') continue;
            }
            if (++read_edges >= std::numeric_limits<uint32_t>::max())
                throw std::runtime_error("Too many graph arcs");
        }
        if (!initialized) throw std::runtime_error("Empty graph file");
        if (snap) {
            vertices_count_ = original_ids_.size();
            labels_ = new Label[vertices_count_](); // SNAP edge lists have no vertex labels.
        } else if (read_edges != declared_edges || std::find(seen.begin(), seen.end(), false) != seen.end()) {
            throw std::runtime_error("Graph counts do not match header");
        }
    } catch (const std::exception& error) {
        throw std::runtime_error(file_path + ":" + std::to_string(line_number) + ": " + error.what());
    }
    // Release the temporary ID lookup before building the large neighbor indexes.
    std::unordered_map<uint64_t, Vertex>().swap(ids);
    BuildTopologyAndIndexes();
}

void Graph::loadDefaultQuery() {
    vertices_count_ = 3;
    labels_ = new Label[3]();
    outgoing_ = {{1}, {2}, {}};
    input_format_ = "builtin_path3";
    BuildTopologyAndIndexes();
}

void Graph::BuildTopologyAndIndexes() {
    std::vector<std::vector<Vertex>> topology(vertices_count_);
    edges_count_ = 0;
    labels_frequency_.clear();
    Label max_label_id = 0;
    for (Vertex u = 0; u < vertices_count_; ++u) {
        auto& arcs = outgoing_[u];
        std::sort(arcs.begin(), arcs.end());
        arcs.erase(std::unique(arcs.begin(), arcs.end()), arcs.end());
        edges_count_ += arcs.size();
        for (Vertex v : arcs) {
            if (u != v) {
                topology[u].push_back(v);
                topology[v].push_back(u);
            }
        }
        ++labels_frequency_[labels_[u]];
        max_label_id = std::max(max_label_id, labels_[u]);
    }
    offsets_ = new uint32_t[vertices_count_ + 1]();
    max_degree_ = 0;
    for (Vertex u = 0; u < vertices_count_; ++u) {
        auto& neighbors = topology[u];
        std::sort(neighbors.begin(), neighbors.end());
        neighbors.erase(std::unique(neighbors.begin(), neighbors.end()), neighbors.end());
        offsets_[u + 1] = offsets_[u] + neighbors.size();
        max_degree_ = std::max(max_degree_, static_cast<uint32_t>(neighbors.size()));
    }
    neighbors_ = new Vertex[offsets_[vertices_count_]];
    for (Vertex u = 0; u < vertices_count_; ++u)
        std::copy(topology[u].begin(), topology[u].end(), neighbors_ + offsets_[u]);
    std::vector<std::vector<Vertex>>().swap(topology);
    outgoing_offsets_.resize(vertices_count_ + 1, 0);
    outgoing_neighbors_.resize(edges_count_);
    for (Vertex u = 0; u < vertices_count_; ++u) {
        outgoing_offsets_[u + 1] = outgoing_offsets_[u] + outgoing_[u].size();
        std::copy(outgoing_[u].begin(), outgoing_[u].end(),
                  outgoing_neighbors_.begin() + outgoing_offsets_[u]);
    }
    std::vector<std::vector<Vertex>>().swap(outgoing_);
    labels_count_ = vertices_count_ ? max_label_id + 1 : 0;
    max_label_frequency_ = 0;
    for (const auto& element : labels_frequency_)
        max_label_frequency_ = std::max(max_label_frequency_, element.second);
    BuildReverseIndex();
    if (enable_edge_index_) buildEdgeIndex();
    if (enable_label_offset_) BuildNLF();
}

void Graph::printGraphMetaData() {
    std::cout << "|V|: " << vertices_count_ << ", |E|: " << edges_count_ << ", |\u03A3|: " << labels_count_ << std::endl;
    std::cout << "Max Degree: " << max_degree_ << ", Max Label Frequency: " << max_label_frequency_ << std::endl;
}


// Directed compressed CSR: M outgoing neighbors, not 2*M undirected entries.
void Graph::loadGraphFromFileCompressed(const std::string& degree_path, const std::string& edge_path,
                                      const std::string& label_path) {
    std::ifstream degrees(degree_path, std::ios::binary);
    std::ifstream arcs(edge_path, std::ios::binary);
    std::ifstream labels(label_path, std::ios::binary);
    int int_size;
    uint32_t declared_edges;
    if (!degrees.read(reinterpret_cast<char*>(&int_size), sizeof(int_size)) ||
        int_size != sizeof(uint32_t) ||
        !degrees.read(reinterpret_cast<char*>(&vertices_count_), sizeof(vertices_count_)) ||
        !degrees.read(reinterpret_cast<char*>(&declared_edges), sizeof(declared_edges)))
        throw std::runtime_error("Invalid compressed graph header");
    std::vector<uint32_t> out_degrees(vertices_count_);
    labels_ = new Label[vertices_count_];
    if (!degrees.read(reinterpret_cast<char*>(out_degrees.data()), vertices_count_ * sizeof(uint32_t)) ||
        !labels.read(reinterpret_cast<char*>(labels_), vertices_count_ * sizeof(Label)))
        throw std::runtime_error("Truncated compressed graph");
    outgoing_.resize(vertices_count_);
    uint64_t total = 0;
    for (Vertex u = 0; u < vertices_count_; ++u) {
        total += out_degrees[u];
        if (total > declared_edges) throw std::runtime_error("Invalid directed CSR degrees");
        outgoing_[u].resize(out_degrees[u]);
        if (!arcs.read(reinterpret_cast<char*>(outgoing_[u].data()), out_degrees[u] * sizeof(Vertex)))
            throw std::runtime_error("Truncated directed CSR arcs");
        for (Vertex v : outgoing_[u])
            if (v >= vertices_count_) throw std::runtime_error("Invalid directed CSR vertex");
    }
    if (total != declared_edges || arcs.peek() != std::char_traits<char>::eof())
        throw std::runtime_error("Expected directed CSR with exactly M arc entries");
    BuildTopologyAndIndexes();
}

void Graph::storeComparessedGraph(const std::string& degree_path, const std::string& edge_path,
                                const std::string& label_path) {
    std::ofstream degrees(degree_path, std::ios::binary);
    std::ofstream arcs(edge_path, std::ios::binary);
    std::ofstream labels(label_path, std::ios::binary);
    int int_size = sizeof(uint32_t);
    degrees.write(reinterpret_cast<const char*>(&int_size), sizeof(int_size));
    degrees.write(reinterpret_cast<const char*>(&vertices_count_), sizeof(vertices_count_));
    degrees.write(reinterpret_cast<const char*>(&edges_count_), sizeof(edges_count_));
    for (Vertex u = 0; u < vertices_count_; ++u) {
        uint32_t count = outgoing_offsets_[u + 1] - outgoing_offsets_[u];
        degrees.write(reinterpret_cast<const char*>(&count), sizeof(count));
    }
    arcs.write(reinterpret_cast<const char*>(outgoingData()), edges_count_ * sizeof(Vertex));
    labels.write(reinterpret_cast<const char*>(labels_), vertices_count_ * sizeof(Label));
    if (!degrees || !arcs || !labels) throw std::runtime_error("Cannot write directed compressed graph");
}

void Graph::buildEdgeIndex() {
    edge_index_ = new sparse_hash_map<uint64_t, std::vector<edge>*>();

    edge cur_edge;
    for (uint32_t u = 0; u < vertices_count_; ++u) {
        uint32_t u_l = getVertexLabel(u);

        uint32_t u_nbrs_cnt;
        const uint32_t* u_nbrs = getVertexNeighbors(u, u_nbrs_cnt);

        cur_edge.vertices_[0] = u;

        for (uint32_t i = 0; i < u_nbrs_cnt; ++i) {
            uint32_t v = u_nbrs[i];
            uint32_t v_l = getVertexLabel(v);

            uint64_t key = (uint64_t) u_l << 32 | v_l;
            cur_edge.vertices_[1] = v;

            if (!edge_index_->contains(key)) {
                (*edge_index_)[key] = new std::vector<edge>();
            }
            (*edge_index_)[key]->emplace_back(cur_edge);
        }
    }

}

void Graph::buildIncomingIndex() {
    if (scan_incoming_) return;
    if (!incoming_offsets_.empty()) return;
    incoming_offsets_.assign(size_t(vertices_count_) + 1, 0);
    for (uint32_t j = 0; j < edges_count_; ++j) ++incoming_offsets_[outgoingData()[j] + 1];
    for (Vertex u = 0; u < vertices_count_; ++u)
        incoming_offsets_[u + 1] += incoming_offsets_[u];
    incoming_neighbors_.resize(edges_count_);
    auto positions = incoming_offsets_;
    for (Vertex u = 0; u < vertices_count_; ++u)
        for (uint32_t j = outgoing_offsets_[u]; j < outgoing_offsets_[u + 1]; ++j) {
            Vertex v = outgoingData()[j];
            incoming_neighbors_[positions[v]++] = u;
        }
}

void Graph::buildCoreTable() {
    core_table_ = new int[vertices_count_];
    GraphOperations::getKCore(this, core_table_);

    for (uint32_t i = 0; i < vertices_count_; ++i) {
        if (core_table_[i] > 1) {
            core_length_ += 1;
        }
    }
}

void Graph::setCSRBufferBytes(uint64_t bytes) {
    std::lock_guard<std::mutex> lock(pool_mutex_);
    for (const auto& row : pool_lru_)
        if (row.values.use_count() > 1) throw std::runtime_error("Cannot resize pinned CSR pool");
    pool_index_.clear(); pool_lru_.clear();
    pool_budget_ = bytes;
    pool_bytes_ = pool_peak_ = pool_hits_ = pool_misses_ = pool_evictions_ = 0;
}

std::shared_ptr<const std::vector<Vertex>> Graph::pinOutgoing(Vertex id) const {
    if (!mapped_outgoing_ || !pool_budget_) return {};
    std::lock_guard<std::mutex> lock(pool_mutex_);
    auto found = pool_index_.find(id);
    if (found != pool_index_.end()) {
        ++pool_hits_;
        pool_lru_.splice(pool_lru_.begin(),pool_lru_,found->second);
        return found->second->values;
    }
    ++pool_misses_;
    uint64_t count = outgoing_offsets_[id+1] - outgoing_offsets_[id];
    // Charge payload plus conservative per-row container/allocation overhead.
    constexpr uint64_t overhead = 256;
    uint64_t bytes = count * sizeof(Vertex) + overhead;
    if (!count || bytes > pool_budget_) return {};
    while (pool_bytes_ + bytes > pool_budget_) {
        auto victim = pool_lru_.end();
        for (auto it = pool_lru_.end(); it != pool_lru_.begin();) {
            --it;
            if (it->values.use_count() == 1) { victim = it; break; }
        }
        if (victim == pool_lru_.end()) return {}; // borrow stable mmap instead
        pool_bytes_ -= victim->values->size() * sizeof(Vertex) + overhead;
        pool_index_.erase(victim->id); pool_lru_.erase(victim); ++pool_evictions_;
    }
    auto values = std::make_shared<const std::vector<Vertex>>(
        mapped_outgoing_ + outgoing_offsets_[id], mapped_outgoing_ + outgoing_offsets_[id+1]);
    pool_lru_.push_front({id,values});
    try { pool_index_.emplace(id,pool_lru_.begin()); }
    catch (...) { pool_lru_.pop_front(); throw; }
    pool_bytes_ += bytes; pool_peak_ = std::max(pool_peak_,pool_bytes_);
    return values;
}
