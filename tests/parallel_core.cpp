#include "../src/subgraph_enumeration.h"
#include <fstream>
#include <atomic>
#include <chrono>
#include <thread>
#include <set>
#include <stdexcept>
#include <cstdio>
#include <unistd.h>

static void require(bool condition) {
    if (!condition) throw std::runtime_error("Parallel callback regression");
}
int main() {
    char directory[] = "/tmp/trifmatch-parallel-XXXXXX";
    require(mkdtemp(directory) != nullptr);
    std::string data_path = std::string(directory) + "/data.graph";
    std::string query_path = std::string(directory) + "/query.graph";
    {
        std::ofstream out(data_path);
        out << "t 8 56\n";
        for (int u = 0; u < 8; ++u) out << "v " << u << " 0 0\n";
        for (int u = 0; u < 8; ++u) for (int v = 0; v < 8; ++v)
            if (u != v) out << "e " << u << " " << v << "\n";
    }
    {
        std::ofstream out(query_path);
        out << "t 3 3\nv 0 0 0\nv 1 0 0\nv 2 0 0\ne 0 1\ne 1 2\ne 2 0\n";
    }
    Graph data(false, false), query(false, false);
    data.loadGraphFromFile(data_path);
    query.loadGraphFromFile(query_path);
    {
        SubgraphEnum engine(&data);
        engine.worker_threads = 4;
        engine.split_threshold = 2;
        engine.result_buffer_rows = 7;
        std::set<std::vector<Vertex>> rows;
        engine.on_match = [&](const std::vector<Vertex>& row) { require(rows.insert(row).second); };
        engine.match(&query, "nd");
        require(rows.size() == 8 * 7 * 6 && rows.size() == engine.emb_count_);
        require(engine.tasks_created_ == engine.tasks_completed_);
        require(engine.tasks_split_ > 0);
    }
    {
        SubgraphEnum engine(&data);
        engine.worker_threads = 4;
        engine.result_buffer_rows = 1000;
        std::set<std::vector<Vertex>> rows;
        engine.on_match = [&](const std::vector<Vertex>& row) { require(rows.insert(row).second); };
        engine.match(&query, "nd", 5);
        require(engine.emb_count_ == 5 && rows.size() == 5);
    }
    {
        SubgraphEnum engine(&data);
        engine.worker_threads = 4;
        engine.split_threshold = 2;
        engine.result_buffer_rows = 1;
        engine.on_match_batch = [](const Vertex*, size_t, size_t) {
            throw std::runtime_error("intentional batch writer failure");
        };
        bool rejected = false;
        try { engine.match(&query, "nd"); }
        catch (const std::runtime_error& error) {
            rejected = std::string(error.what()) == "intentional batch writer failure";
        }
        require(rejected); // workers must join and propagate the exception, without deadlock
    }
    {
        SubgraphEnum engine(&data);
        engine.worker_threads = 4;
        engine.split_threshold = 2;
        engine.result_buffer_rows = 4;
        std::atomic<uint64_t> exported{0};
        engine.on_match_batch = [&](const Vertex*, size_t count, size_t) {
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
            exported.fetch_add(count);
        };
        engine.match(&query, "nd", std::nullopt, 1);
        require(engine.timed_out_);
        require(engine.emb_count_ == exported.load());
        require(engine.emb_count_ > 0 && engine.emb_count_ < 8 * 7 * 6);
    }
    std::remove(data_path.c_str());
    std::remove(query_path.c_str());
    rmdir(directory);
}
