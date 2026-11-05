// Independent SNAP/TCSR audit. No TriFMatch headers, graph loader or matcher.
// Compile: g++ -O3 -std=c++17 scripts/audit_cycle3.cpp -lz -o /tmp/audit-cycle3
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <vector>
#include <zlib.h>

static void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
template<class T> T word(std::istream& in) {
    // Decode explicitly little endian, independently of the production reader.
    unsigned char bytes[sizeof(T)];
    in.read(reinterpret_cast<char*>(bytes), sizeof(T));
    require(bool(in), "Truncated TCSR");
    T result = 0;
    for (size_t i = 0; i < sizeof(T); ++i) result |= T(bytes[i]) << (8 * i);
    return result;
}
static uint64_t key(uint32_t a, uint32_t b) { return (uint64_t(a) << 32) | b; }
struct Mapping {
    uint32_t a, b, c;
    bool operator<(const Mapping& other) const {
        return std::tie(a, b, c) < std::tie(other.a, other.b, other.c);
    }
    bool operator==(const Mapping& other) const {
        return a == other.a && b == other.b && c == other.c;
    }
};

static uint64_t cycles(const std::vector<uint64_t>& edges, uint32_t max_id,
                       std::vector<Mapping>* mappings = nullptr) {
    std::vector<std::vector<uint32_t>> out(size_t(max_id) + 1), in(size_t(max_id) + 1);
    for (uint64_t e : edges) {
        uint32_t a = e >> 32, b = uint32_t(e);
        if (a == b) continue; // Injective cycles cannot use loops.
        out[a].push_back(b);
        in[b].push_back(a);
    }
    // Sorted edges give sorted, unique out and in lists without the engine's CSR.
    uint64_t oriented_cycles = 0;
    auto record = [&](uint32_t a, uint32_t b, uint32_t c) {
        ++oriented_cycles;
        if (mappings) {
            mappings->push_back({a, b, c});
            mappings->push_back({b, c, a});
            mappings->push_back({c, a, b});
        }
    };
    for (uint32_t a = 0; a <= max_id; ++a) {
        for (uint32_t b : out[a]) {
            if (b <= a) continue;
            // Canonical minimum a: count each orientation once, then restore rotations.
            auto x = std::upper_bound(out[b].begin(), out[b].end(), a), xe = out[b].end();
            auto y = std::upper_bound(in[a].begin(), in[a].end(), a), ye = in[a].end();
            if ((xe - x) * 8 < ye - y) {
                for (; x != xe; ++x) if (std::binary_search(y, ye, *x)) record(a, b, *x);
            } else if ((ye - y) * 8 < xe - x) {
                for (; y != ye; ++y) if (std::binary_search(x, xe, *y)) record(a, b, *y);
            } else {
                while (x != xe && y != ye) {
                    if (*x < *y) ++x;
                    else if (*y < *x) ++y;
                    else { record(a, b, *x); ++x; ++y; }
                }
            }
        }
    }
    return oriented_cycles * 3;
}

static void compare_mapping_file(const char* path, const std::vector<Mapping>& expected) {
    std::ifstream file(path);
    require(bool(file), "Cannot open mapping JSON");
    std::string line;
    bool reading = false, finished = false, correct_order = false;
    std::vector<Mapping> actual;
    actual.reserve(expected.size());
    while (std::getline(file, line)) {
        if (!reading) {
            if (line.find("\"query_vertex_ids\": [0,1,2]") != std::string::npos) correct_order = true;
            if (line.find("\"matches\": [") != std::string::npos) reading = true;
            continue;
        }
        size_t first = line.find_first_not_of(" \t\r");
        if (first == std::string::npos) continue;
        if (line[first] == ']') { finished = true; break; }
        require(line[first] == '[', "Invalid mapping row");
        const char* cursor = line.c_str() + first + 1;
        uint32_t ids[3];
        for (int i = 0; i < 3; ++i) {
            require(*cursor >= '0' && *cursor <= '9', "Invalid mapping ID");
            char* end;
            uint64_t id = std::strtoull(cursor, &end, 10);
            require(id <= UINT32_MAX, "Mapping ID outside audit range");
            ids[i] = id;
            require(*end == (i == 2 ? ']' : ','), "Invalid mapping width");
            cursor = end + 1;
        }
        require(actual.size() < expected.size(), "Too many mappings");
        actual.push_back({ids[0], ids[1], ids[2]});
    }
    require(correct_order && finished, "Missing query order or incomplete mapping array");
    std::sort(actual.begin(), actual.end());
    require(actual == expected, "Full mapping multiset differs from independent oracle");
    std::cerr << "Exact full mapping multiset verified: " << path << " (" << actual.size() << ")\n";
}

int main(int argc, char** argv) {
    try {
        require(argc == 6 || argc == 8, "Usage: audit SNAP.gz CACHE.tcsr SUBGRAPH.txt REPORT.json VERTEX_COUNT [MAPPINGS_1.json MAPPINGS_4.json]");
        uint32_t endian = 1;
        require(*reinterpret_cast<char*>(&endian) == 1, "Audit requires little endian host");
        std::vector<uint64_t> edges;
        uint64_t raw_loops = 0;
        gzFile snap = gzopen(argv[1], "rb");
        require(snap != nullptr, "Cannot open SNAP gzip");
        char line[4096];
        while (gzgets(snap, line, sizeof(line))) {
            char* cursor = line;
            while (*cursor == ' ' || *cursor == '\t') ++cursor;
            if (*cursor == '#' || *cursor == '\n' || *cursor == '\r' || !*cursor) continue;
            require(*cursor >= '0' && *cursor <= '9', "Invalid SNAP source ID");
            char* end;
            uint64_t a = std::strtoull(cursor, &end, 10);
            cursor = end;
            while (*cursor == ' ' || *cursor == '\t') ++cursor;
            require(*cursor >= '0' && *cursor <= '9', "Invalid SNAP target ID");
            uint64_t b = std::strtoull(cursor, &end, 10);
            while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
            require(!*end, "Extra SNAP fields or truncated line");
            require(std::max(a, b) < 100000000, "Audit supports IDs below 100 million");
            edges.push_back(key(a, b));
            raw_loops += a == b;
        }
        int error;
        gzerror(snap, &error);
        require(error == Z_OK || error == Z_STREAM_END, "Gzip integrity failure");
        require(gzclose(snap) == Z_OK, "Gzip close failed");
        uint64_t raw_edges = edges.size();
        std::sort(edges.begin(), edges.end());
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
        require(!edges.empty(), "Empty graph unsupported by this dataset audit");
        std::cerr << "SNAP parsed/sorted: " << raw_edges << " records\n";

        std::ifstream cache(argv[2], std::ios::binary);
        char magic[8]; cache.read(magic, 8);
        require(std::memcmp(magic, "TRIFCSR1", 8) == 0, "Bad TCSR magic");
        require(word<uint32_t>(cache) == 1, "Bad TCSR version");
        uint32_t flags = word<uint32_t>(cache);
        require(flags == 1 || flags == 3, "Bad TCSR flags");
        uint64_t n = word<uint64_t>(cache), m = word<uint64_t>(cache);
        word<uint64_t>(cache); word<uint64_t>(cache); word<uint64_t>(cache);
        require(n < 100000000 && m < uint64_t(1) << 32, "Oversized TCSR");
        for (uint64_t i = 0; i < n; ++i)
            require(word<uint32_t>(cache) == 0, "Dataset labels must all be zero");
        std::vector<uint32_t> ids(n);
        for (uint64_t i = 0; i < n; ++i) {
            uint64_t id = flags & 2 ? word<uint64_t>(cache) : i;
            require(id < 100000000, "Oversized TCSR original ID");
            ids[i] = id;
        }
        std::vector<uint32_t> offsets(n + 1);
        for (auto& offset : offsets) offset = word<uint32_t>(cache);
        require(offsets.front() == 0 && offsets.back() == m, "Bad CSR boundaries");
        require(std::is_sorted(offsets.begin(), offsets.end()), "Bad CSR offsets");
        std::vector<uint64_t> stored;
        stored.reserve(m);
        uint64_t stored_loops = 0, adjacent_duplicates = 0;
        for (uint64_t u = 0; u < n; ++u) {
            uint32_t previous = 0;
            for (uint32_t j = offsets[u]; j < offsets[u + 1]; ++j) {
                uint32_t v = word<uint32_t>(cache);
                require(v < n, "Bad CSR endpoint");
                if (j > offsets[u]) {
                    require(v >= previous, "Unsorted CSR neighbors");
                    adjacent_duplicates += v == previous;
                }
                previous = v;
                stored.push_back(key(ids[u], ids[v]));
                stored_loops += u == v;
            }
        }
        std::sort(stored.begin(), stored.end());
        require(stored == edges, "SNAP unique edges differ from decoded TCSR edges");
        require(adjacent_duplicates == 0, "TCSR contains duplicate arcs");
        stored.clear(); stored.shrink_to_fit();
        std::vector<uint32_t> vertices;
        uint32_t max_id = 0;
        for (uint64_t e : edges) max_id = std::max({max_id, uint32_t(e >> 32), uint32_t(e)});
        std::vector<bool> present(size_t(max_id) + 1, false);
        for (uint64_t e : edges) present[e >> 32] = present[uint32_t(e)] = true;
        for (uint32_t i = 0; i <= max_id; ++i) if (present[i]) vertices.push_back(i);
        auto sorted_ids = ids;
        std::sort(sorted_ids.begin(), sorted_ids.end());
        require(sorted_ids == vertices, "TCSR original vertex IDs differ from SNAP");
        size_t selected = std::min<size_t>(std::stoull(argv[5]), vertices.size());
        require(selected > 0, "Subgraph needs at least one vertex");
        uint32_t threshold = vertices[selected - 1];
        std::vector<uint64_t> subedges;
        std::ofstream sub(argv[3]);
        for (uint64_t e : edges)
            if ((e >> 32) <= threshold && uint32_t(e) <= threshold) subedges.push_back(e);
        // SNAP text suffices: isolated vertices cannot participate in a cycle.
        for (uint64_t e : subedges) sub << (e >> 32) << ' ' << uint32_t(e) << '\n';
        sub.close(); require(bool(sub), "Cannot write subgraph");
        uint64_t sub_count = cycles(subedges, threshold);
        std::cerr << "Independent induced subgraph count: " << sub_count << '\n';
        uint64_t full_count = cycles(edges, max_id);
        std::cerr << "Independent full graph count: " << full_count << '\n';
        if (argc == 8) {
            std::vector<Mapping> expected;
            expected.reserve(full_count);
            require(cycles(edges, max_id, &expected) == full_count, "Oracle count changed");
            std::sort(expected.begin(), expected.end());
            require(std::adjacent_find(expected.begin(), expected.end()) == expected.end(),
                    "Independent oracle emitted duplicate mappings");
            compare_mapping_file(argv[6], expected);
            compare_mapping_file(argv[7], expected);
        }
        std::ofstream report(argv[4]);
        report << "{\n  \"raw_edges\": " << raw_edges
               << ",\n  \"unique_edges\": " << edges.size()
               << ",\n  \"raw_duplicate_edges\": " << raw_edges - edges.size()
               << ",\n  \"raw_self_loops\": " << raw_loops
               << ",\n  \"tcsr_self_loops\": " << stored_loops
               << ",\n  \"tcsr_duplicate_edges\": " << adjacent_duplicates
               << ",\n  \"tcsr_edges_equal_snap_unique_edges\": true"
               << ",\n  \"tcsr_vertices_equal_snap_vertices\": true"
               << ",\n  \"vertices\": " << vertices.size()
               << ",\n  \"selected_vertices\": " << selected
               << ",\n  \"selected_max_original_id\": " << threshold
               << ",\n  \"subgraph_edges\": " << subedges.size()
               << ",\n  \"subgraph_independent_mappings\": " << sub_count
               << ",\n  \"full_independent_mappings\": " << full_count
               << ",\n  \"full_mapping_sets_equal_independent_oracle_1_and_4_threads\": "
               << (argc == 8 ? "true" : "null") << "\n}\n";
        require(bool(report), "Cannot write audit report");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
