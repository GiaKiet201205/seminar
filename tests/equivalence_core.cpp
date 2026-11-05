#include "../src/successor_equivalent_cache.h"
#include <fstream>
#include <numeric>
#include <set>
#include <stdexcept>
#include <cstdio>
#include <unistd.h>

static void require(bool condition) {
    if (!condition) throw std::runtime_error("Successor-equivalence semantic regression");
}
static void write_graph(const std::string& path, const std::vector<Label>& labels,
                        const std::vector<std::pair<Vertex, Vertex>>& arcs) {
    std::ofstream out(path);
    out << "t " << labels.size() << " " << arcs.size() << "\n";
    for (size_t u = 0; u < labels.size(); ++u) out << "v " << u << " " << labels[u] << " 0\n";
    for (auto arc : arcs) out << "e " << arc.first << " " << arc.second << "\n";
}
int main() {
    char directory[] = "/tmp/trifmatch-equivalence-XXXXXX";
    require(mkdtemp(directory) != nullptr);
    std::string query_path = std::string(directory) + "/query.graph";
    std::string data_path = std::string(directory) + "/data.graph";
    std::vector<Label> labels = {0, 0, 1, 1, 2, 2, 3, 4};
    std::vector<std::pair<Vertex, Vertex>> arcs = {
        {0,2},{0,3},{1,2},{1,3},{2,4},{2,5},{3,4},{3,5},{4,6},{5,6},{6,7}};
    write_graph(query_path, labels, arcs);
    {
        Graph query(false);
        query.loadGraphFromFile(query_path);
        std::vector<Vertex> order = {0,0,1,2,3,4,5,6,7};
        SuccessorEquivalentCache cache(order, &query, &query, true);
        require(cache.groupCount() == 3);
        std::set<std::vector<Vertex>> matches;
        require(cache.expand(order, [&](const std::vector<Vertex>& mapping) {
            for (auto arc : arcs)
                require(query.checkEdgeExistence(mapping[arc.first + 1], mapping[arc.second + 1]));
            require(matches.insert(mapping).second);
            return true;
        }, [] { return false; }));
        require(matches.size() == 8); // independent permutations of three directed twin pairs
    }
    labels = {1,0,0,2};
    write_graph(query_path, labels, {{0,1},{2,0},{1,3},{2,3}});
    write_graph(data_path, labels, {{0,2},{1,0},{1,3},{2,3}});
    {
        Graph query(false), data(false);
        query.loadGraphFromFile(query_path);
        data.loadGraphFromFile(data_path);
        std::vector<Vertex> order = {0,0,1,2,3};
        std::vector<Vertex> mapping = {0,0,2,1,3};
        SuccessorEquivalentCache cache(order, &query, &data, true);
        require(cache.groupCount() == 1);
        // The numerically sorted prefix is invalid; the unsorted one is canonical.
        require(cache.isCanonical(3, mapping));
        size_t count = 0;
        require(cache.expand(mapping, [&](const std::vector<Vertex>& actual) {
            require(actual == mapping);
            ++count;
            return true;
        }, [] { return false; }));
        require(count == 1);
    }
    write_graph(query_path, labels, {{0,1},{0,2},{1,3},{3,2}});
    {
        Graph query(false);
        query.loadGraphFromFile(query_path);
        SuccessorEquivalentCache cache({0,0,1,2,3}, &query, &query, true);
        require(cache.groupCount() == 0); // outgoing and incoming successor roles differ
    }
    std::remove(query_path.c_str());
    std::remove(data_path.c_str());
    rmdir(directory);
}
