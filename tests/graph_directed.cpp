#include "graph/graph.h"
#include <fstream>
#include <stdexcept>
#include <cstdio>
#include <unistd.h>

static void require(bool condition) {
    if (!condition) throw std::runtime_error("Directed graph regression failed");
}

static void verify(const Graph& graph) {
    require(graph.getVerticesCount() == 4);
    require(graph.getEdgesCount() == 5); // Duplicate 0 -> 1 is collapsed.
    require(graph.getTopologyEdgesCount() == 3); // Reciprocal arcs share a planning edge.
    require(graph.checkEdgeExistence(0, 1));
    require(!graph.checkEdgeExistence(1, 0));
    require(graph.checkEdgeExistence(1, 2));
    require(graph.checkEdgeExistence(2, 1));
    require(graph.checkEdgeExistence(2, 2));
    require(graph.checkEdgeExistence(3, 0));
    require(!graph.checkEdgeExistence(0, 3));
    require(graph.checkEdgeExistence(0, 1, 2));
    require(!graph.checkEdgeExistence(0, 1, 1));
    require(graph.checkAdjacency(0, 3) && graph.checkAdjacency(3, 0));
    require(graph.getVertexDegree(2) == 1); // Self-loop excluded from planning.
    require(graph.getVertexLabel(0) == 2);
    require(graph.getLabelsFrequency(2) == 2);
}

int main() {
    char directory[] = "/tmp/trifmatch-directed-XXXXXX";
    require(mkdtemp(directory) != nullptr);
    const std::string prefix = std::string(directory) + "/graph";
    const std::string text = prefix + ".txt";
    const std::string degrees = prefix + ".deg";
    const std::string arcs = prefix + ".adj";
    const std::string labels = prefix + ".label";
    {
        std::ofstream output(text);
        output << "t 4 6\nv 3 1 0\nv 1 2 99\nv 2 0 0\nv 0 2 0\n"
               << "e 0 1\ne 2 1\ne 1 2\ne 2 2\ne 3 0\ne 0 1\n";
    }
    {
        Graph original(true);
        original.loadGraphFromFile(text);
        verify(original);
        original.storeComparessedGraph(degrees, arcs, labels);
        Graph restored(true);
        restored.loadGraphFromFileCompressed(degrees, arcs, labels);
        verify(restored);
    }
    // A legacy undirected CSR must not be silently treated as directed CSR.
    {
        std::ofstream output(arcs, std::ios::binary | std::ios::app);
        Vertex extra = 0;
        output.write(reinterpret_cast<const char*>(&extra), sizeof(extra));
    }
    bool rejected = false;
    try {
        Graph invalid(false);
        invalid.loadGraphFromFileCompressed(degrees, arcs, labels);
    } catch (const std::runtime_error&) { rejected = true; }
    require(rejected);
    std::remove(text.c_str());
    std::remove(degrees.c_str());
    std::remove(arcs.c_str());
    std::remove(labels.c_str());
    rmdir(directory);
}
