#include "../src/lazy_candidates.h"
#include <fstream>
#include <stdexcept>
#include <cstdio>
#include <unistd.h>

static void require(bool condition) {
    if (!condition) throw std::runtime_error("Lazy candidate semantic regression");
}
static void write_query(const std::string& path, const std::vector<std::pair<Vertex, Vertex>>& arcs) {
    std::ofstream out(path);
    out << "t 4 " << arcs.size() << "\n";
    for (Vertex u = 0; u < 4; ++u) out << "v " << u << " 0 0\n";
    for (auto arc : arcs) out << "e " << arc.first << " " << arc.second << "\n";
}
static std::vector<Vertex> values(CandidateView view) {
    return view.count ? std::vector<Vertex>(view.values, view.values + view.count) : std::vector<Vertex>{};
}
int main() {
    char directory[] = "/tmp/trifmatch-lazy-XXXXXX";
    require(mkdtemp(directory) != nullptr);
    std::string data_path = std::string(directory) + "/data.graph";
    std::string query_path = std::string(directory) + "/query.graph";
    {
        std::ofstream out(data_path);
        out << "t 3000 " << 1997 + 1999 + 3 << "\n";
        for (Vertex u = 0; u < 3000; ++u) out << "v " << u << " 0 0\n";
        for (Vertex v = 3; v < 2000; ++v) out << "e 0 " << v << "\n";
        for (Vertex v = 1000; v < 2999; ++v) out << "e 1 " << v << "\n";
        for (Vertex v = 1500; v < 1503; ++v) out << "e 2 " << v << "\n";
    }
    Graph data(false, false);
    data.loadGraphFromFile(data_path);
    require(!data.hasEdgeIndex());
    write_query(query_path, {{0,3},{1,3},{2,3}});
    {
        Graph query(false, false);
        query.loadGraphFromFile(query_path);
        std::vector<Vertex> order = {0,0,1,2,3}, embedding = {0,0,1,2,0};
        LazyCandidates ordered(&query, &data, order, true), unsorted(&query, &data, order, false);
        std::vector<Vertex> expected = {1500,1501,1502};
        require(values(ordered.prepare(4, embedding)) == expected);
        LazyCandidates streaming(&query, &data, order, true, 0);
        auto streamed = streaming.prepare(4, embedding);
        require(!streamed.exact && streaming.scan_fallbacks == 1 && streaming.peak_buffer_bytes == 0);
        std::vector<Vertex> accepted;
        for (uint32_t i = 0; i < streamed.count; ++i)
            if (streaming.accepts(4, streamed.values[i], embedding)) accepted.push_back(streamed.values[i]);
        require(accepted == expected);
        require(values(unsorted.prepare(4, embedding)) == expected);
        // Future slots deliberately contain different bindings. Lookahead must
        // ignore them, and must invalidate its cache when another depth binds.
        LazyCandidates lookahead(&query, &data, order);
        require(values(lookahead.prepare(4, embedding, 1)).size() == 1997);
        lookahead.release(4);
        require(values(lookahead.prepare(4, embedding, 2)).size() == 1000);
        lookahead.release(4);
        require(values(lookahead.prepare(4, embedding, 3)) == expected);
        require(ordered.peak_buffer_bytes <= 2 * expected.size() * sizeof(Vertex));
        require(unsorted.peak_buffer_bytes > 100 * ordered.peak_buffer_bytes);
        std::cout << "Intersection buffers (bytes): " << unsorted.peak_buffer_bytes
                  << " -> " << ordered.peak_buffer_bytes << std::endl;
        ordered.release(4);
        require(values(ordered.prepare(4, embedding)) == expected);
        require(ordered.computations == 1 && ordered.cache_hits == 1);
        ordered.release(4);
        embedding[2] = 3; // New dependency has no outgoing neighbors.
        require(ordered.prepare(4, embedding).count == 0);
        ordered.release(4);
        embedding[2] = 1;
        require(values(ordered.prepare(4, embedding)) == expected);
    }
    // Same predecessor bindings: share a live ancestor's computed intersection.
    write_query(query_path, {{0,2},{1,2},{0,3},{1,3}});
    {
        Graph query(false, false);
        query.loadGraphFromFile(query_path);
        std::vector<Vertex> order = {0,0,1,2,3}, embedding = {0,0,1,10,0};
        LazyCandidates provider(&query, &data, order);
        auto before = values(provider.prepare(3, embedding));
        require(values(provider.prepare(4, embedding)) == before && provider.shared_hits == 1);
        provider.release(4); provider.release(3);
        embedding[1] = 2;
        auto after = values(provider.prepare(3, embedding));
        require(after == std::vector<Vertex>({1500,1501,1502}));
        require(values(provider.prepare(4, embedding)) == after && provider.shared_hits == 2);
    }
    // Incoming direction is a different structural operand, never a cache alias.
    write_query(query_path, {{0,2},{3,0}});
    {
        Graph query(false, false);
        query.loadGraphFromFile(query_path);
        LazyCandidates provider(&query, &data, {0,0,1,2,3});
        std::vector<Vertex> embedding = {0,1500,1,0,0};
        require(provider.prepare(3, embedding).count == 0);
        require(values(provider.prepare(4, embedding)) == std::vector<Vertex>({0,1,2}));
        require(provider.shared_hits == 0);
    }
    std::remove(data_path.c_str());
    std::remove(query_path.c_str());
    rmdir(directory);
}
