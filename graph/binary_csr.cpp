#include "graph.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <unordered_set>
#include <zlib.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace {
// Version 1 uses little-endian uint32/uint64 words, without native struct padding.
static_assert(sizeof(Vertex) == 4 && sizeof(Label) == 4 && sizeof(edge) == 8, "Unsupported binary CSR word sizes");
constexpr char magic[] = "TRIFCSR1";
constexpr uint64_t header_bytes = 56;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void check_binary_host_endian() {
    uint32_t value = 1;
    require(*reinterpret_cast<unsigned char*>(&value) == 1, "Binary CSR requires a little-endian host");
}
struct Writer {
    std::ofstream stream;
    uLong checksum = crc32(0, Z_NULL, 0);
    explicit Writer(const std::string& path) : stream(path, std::ios::binary) {
        stream.exceptions(std::ios::badbit | std::ios::failbit);
    }
    void block(const void* data, uint64_t bytes) {
        const char* cursor = static_cast<const char*>(data);
        while (bytes) {
            auto size = static_cast<uInt>(std::min<uint64_t>(bytes, 1024 * 1024));
            stream.write(cursor, size);
            checksum = crc32(checksum, reinterpret_cast<const Bytef*>(cursor), size);
            cursor += size;
            bytes -= size;
        }
    }
    template<class T> void word(T value) { block(&value, sizeof(value)); }
};
struct Reader {
    std::ifstream stream;
    uLong checksum = crc32(0, Z_NULL, 0);
    explicit Reader(const std::string& path) : stream(path, std::ios::binary) {
        stream.exceptions(std::ios::badbit | std::ios::failbit);
    }
    void block(void* data, uint64_t bytes) {
        char* cursor = static_cast<char*>(data);
        while (bytes) {
            auto size = static_cast<uInt>(std::min<uint64_t>(bytes, 1024 * 1024));
            stream.read(cursor, size);
            checksum = crc32(checksum, reinterpret_cast<const Bytef*>(cursor), size);
            cursor += size;
            bytes -= size;
        }
    }
    template<class T> T word() { T value; block(&value, sizeof(value)); return value; }
    void endpoints(uint64_t count, uint64_t vertices) {
        std::vector<Vertex> chunk(65536);
        while (count) {
            size_t length = std::min<uint64_t>(count, chunk.size());
            block(chunk.data(), length * sizeof(Vertex));
            for (size_t i = 0; i < length; ++i)
                require(chunk[i] < vertices, "Invalid mapped CSR endpoint");
            count -= length;
        }
    }
};
uint64_t file_bytes(uint64_t n, uint64_t m, uint64_t weak, uint64_t labels,
                    uint64_t groups, bool ids) {
    return header_bytes + n * (ids ? 16 : 8) + 8 * (n + 1) + 4 * m +
           12 * weak + 4 * (labels + 1) + 16 * groups + 4;
}
void offsets_valid(const uint32_t* offsets, uint32_t n, uint32_t total) {
    require(offsets[0] == 0 && offsets[n] == total, "Invalid binary CSR offsets");
    for (uint32_t u = 0; u < n; ++u)
        require(offsets[u] <= offsets[u + 1], "Nonmonotonic binary CSR offsets");
}
}

void Graph::storeBinaryCSR(const std::string& file_path) const {
    check_binary_host_endian();
    require(edge_index_ != nullptr, "Build the edge index before saving a complete binary CSR cache");
    namespace fs = std::filesystem;
    const std::string partial = file_path + ".part";
    require(!fs::exists(file_path) && !fs::exists(partial), "Binary CSR output already exists");
    if (!fs::path(file_path).parent_path().empty()) fs::create_directories(fs::path(file_path).parent_path());
    try {
        Writer writer(partial);
        writer.block(magic, 8);
        writer.word<uint32_t>(1);
        writer.word<uint32_t>(original_ids_.empty() ? 1 : 3); // directed + optional original IDs
        writer.word<uint64_t>(vertices_count_);
        writer.word<uint64_t>(edges_count_);
        writer.word<uint64_t>(offsets_[vertices_count_]);
        writer.word<uint64_t>(labels_count_);
        writer.word<uint64_t>(edge_index_->size());
        writer.block(labels_, uint64_t(vertices_count_) * sizeof(Label));
        if (!original_ids_.empty()) writer.block(original_ids_.data(), uint64_t(vertices_count_) * 8);
        writer.block(outgoing_offsets_.data(), uint64_t(vertices_count_ + 1) * 4);
        writer.block(outgoingData(), uint64_t(edges_count_) * 4);
        writer.block(offsets_, uint64_t(vertices_count_ + 1) * 4);
        writer.block(neighbors_, uint64_t(offsets_[vertices_count_]) * 4);
        writer.block(reverse_index_offsets_, uint64_t(labels_count_ + 1) * 4);
        writer.block(reverse_index_, uint64_t(vertices_count_) * 4);
        for (const auto& entry : *edge_index_) {
            writer.word<uint64_t>(entry.first);
            writer.word<uint64_t>(entry.second->size());
            writer.block(entry.second->data(), uint64_t(entry.second->size()) * sizeof(edge));
        }
        uint32_t checksum = writer.checksum;
        writer.stream.write(reinterpret_cast<const char*>(&checksum), sizeof(checksum));
        writer.stream.close();
        fs::create_hard_link(partial, file_path); // publish atomically, never overwrite
        fs::remove(partial);
    } catch (...) {
        std::error_code ignored;
        fs::remove(partial, ignored);
        throw;
    }
}

void Graph::releaseMapping() {
    if (mapped_file_) munmap(mapped_file_, mapped_bytes_);
    mapped_file_ = nullptr;
    mapped_bytes_ = 0;
}

void Graph::loadBinaryCSR(const std::string& file_path, bool mapped) {
    check_binary_host_endian();
    Reader reader(file_path);
    char found_magic[8];
    reader.block(found_magic, 8);
    require(std::memcmp(found_magic, magic, 8) == 0, "Not a TriFMatch binary CSR file");
    require(reader.word<uint32_t>() == 1, "Unsupported binary CSR version");
    uint32_t flags = reader.word<uint32_t>();
    require(flags == 1 || flags == 3, "Invalid directed binary CSR flags");
    uint64_t n = reader.word<uint64_t>(), m = reader.word<uint64_t>();
    uint64_t weak = reader.word<uint64_t>(), labels = reader.word<uint64_t>();
    uint64_t groups = reader.word<uint64_t>();
    const auto maximum = std::numeric_limits<uint32_t>::max();
    require(n < maximum && m < maximum && weak < maximum && labels < maximum && groups <= weak,
            "Binary CSR counts exceed supported range");
    require((n == 0) == (labels == 0), "Invalid binary CSR label count");
    require(std::filesystem::file_size(file_path) == file_bytes(n, m, weak, labels, groups, flags & 2),
            "Binary CSR file size does not match header");
    if (mapped) {
        require(!enable_edge_index_ && !enable_label_offset_, "Mapped CSR requires lazy graph indexes");
        int descriptor = ::open(file_path.c_str(), O_RDONLY);
        require(descriptor >= 0, "Cannot open mapped CSR");
        mapped_bytes_ = std::filesystem::file_size(file_path);
        void* address = mmap(nullptr, mapped_bytes_, PROT_READ, MAP_PRIVATE, descriptor, 0);
        ::close(descriptor);
        require(address != MAP_FAILED, "Cannot map CSR file");
        mapped_file_ = address;
        madvise(mapped_file_, mapped_bytes_, MADV_RANDOM);
    }
    vertices_count_ = n; edges_count_ = m; labels_count_ = labels;
    labels_ = new Label[n];
    reader.block(labels_, n * 4);
    if (flags & 2) {
        original_ids_.resize(n);
        reader.block(original_ids_.data(), n * 8);
    }
    outgoing_offsets_.resize(n + 1);
    reader.block(outgoing_offsets_.data(), (n + 1) * 4);
    if (mapped) {
        mapped_outgoing_ = reinterpret_cast<const Vertex*>(static_cast<const char*>(mapped_file_) +
                            static_cast<uint64_t>(reader.stream.tellg()));
        reader.endpoints(m, n);
    } else {
        outgoing_neighbors_.resize(m);
        reader.block(outgoing_neighbors_.data(), m * 4);
    }
    offsets_ = new uint32_t[n + 1];
    reader.block(offsets_, (n + 1) * 4);
    if (mapped) {
        neighbors_ = reinterpret_cast<Vertex*>(static_cast<char*>(mapped_file_) +
                       static_cast<uint64_t>(reader.stream.tellg()));
        mapped_topology_ = true;
        reader.endpoints(weak, n);
    } else {
        neighbors_ = new Vertex[weak];
        reader.block(neighbors_, weak * 4);
    }
    reverse_index_offsets_ = new uint32_t[labels + 1];
    reverse_index_ = new uint32_t[n];
    reader.block(reverse_index_offsets_, (labels + 1) * 4);
    reader.block(reverse_index_, n * 4);
    if (enable_edge_index_) edge_index_ = new sparse_hash_map<uint64_t, std::vector<edge>*>();
    std::unordered_set<uint64_t> seen_keys;
    std::vector<edge> chunk;
    if (!enable_edge_index_) chunk.resize(65536);
    uint64_t indexed_edges = 0;
    for (uint64_t i = 0; i < groups; ++i) {
        uint64_t key = reader.word<uint64_t>(), count = reader.word<uint64_t>();
        require((key >> 32) < labels && uint32_t(key) < labels &&
                seen_keys.insert(key).second,
                "Invalid binary CSR edge-index key");
        require(count > 0 && count <= weak - indexed_edges, "Invalid binary CSR edge-index count");
        if (enable_edge_index_) {
            auto* edges = new std::vector<edge>(count);
            (*edge_index_)[key] = edges;
            reader.block(edges->data(), count * sizeof(edge));
        } else {
            // Consume and checksum the on-disk index without retaining it in RAM.
            for (uint64_t offset = 0; offset < count;) {
                size_t length = std::min<uint64_t>(chunk.size(), count - offset);
                reader.block(chunk.data(), length * sizeof(edge));
                for (size_t j = 0; j < length; ++j) {
                    Vertex u = chunk[j].vertices_[0], v = chunk[j].vertices_[1];
                    require(u < n && v < n, "Invalid binary CSR indexed endpoint");
                    require(labels_[u] == (key >> 32) && labels_[v] == uint32_t(key),
                            "Invalid binary CSR indexed label");
                }
                offset += length;
            }
        }
        indexed_edges += count;
    }
    require(indexed_edges == weak, "Incomplete binary CSR edge index");
    uint32_t checksum;
    reader.stream.read(reinterpret_cast<char*>(&checksum), sizeof(checksum));
    require(checksum == reader.checksum, "Binary CSR checksum mismatch; convert the source again");
    offsets_valid(outgoing_offsets_.data(), n, m);
    offsets_valid(offsets_, n, weak);
    offsets_valid(reverse_index_offsets_, labels, n);
    labels_frequency_.clear();
    max_degree_ = max_label_frequency_ = 0;
    for (Label label = 0; label < labels; ++label) {
        uint32_t count = reverse_index_offsets_[label + 1] - reverse_index_offsets_[label];
        if (count) labels_frequency_[label] = count;
        max_label_frequency_ = std::max(max_label_frequency_, count);
    }
    for (Vertex u = 0; u < n; ++u) {
        require(labels_[u] < labels, "Invalid binary CSR vertex label");
        require(reverse_index_[u] < n, "Invalid binary CSR label index");
        max_degree_ = std::max(max_degree_, offsets_[u + 1] - offsets_[u]);
    }
    if (!mapped) {
        for (Vertex v : outgoing_neighbors_) require(v < n, "Invalid binary CSR arc endpoint");
        for (uint64_t j = 0; j < weak; ++j) require(neighbors_[j] < n, "Invalid binary CSR topology endpoint");
    }
    if (edge_index_) for (const auto& entry : *edge_index_) {
        for (const edge& item : *entry.second) {
            Vertex u = item.vertices_[0], v = item.vertices_[1];
            require(u < n && v < n, "Invalid binary CSR indexed endpoint");
            require(labels_[u] == (entry.first >> 32) && labels_[v] == uint32_t(entry.first),
                    "Invalid binary CSR indexed label");
        }
    }
    input_format_ = "binary_csr";
    if (enable_label_offset_) BuildNLF();
}
