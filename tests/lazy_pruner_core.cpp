#include "../src/lazy_pruner.h"
#include "../src/parallel_work_queue.h"
#include <fstream>
#include <stdexcept>
#include <unistd.h>

static void check(bool value, int line) {
    if (!value) throw std::runtime_error("Lazy pruning regression at line " + std::to_string(line));
}
#define require(...) check(bool(__VA_ARGS__), __LINE__)
static void write(const std::string& path, const std::vector<Label>& labels,
                  const std::vector<std::pair<Vertex, Vertex>>& arcs) {
    std::ofstream out(path);
    out << "t " << labels.size() << " " << arcs.size() << "\n";
    for (size_t i = 0; i < labels.size(); ++i) out << "v " << i << " " << labels[i] << " 0\n";
    for (auto arc : arcs) out << "e " << arc.first << " " << arc.second << "\n";
}
int main() {
    char directory[] = "/tmp/trifmatch-pruner-XXXXXX";
    require(mkdtemp(directory));
    std::string d = std::string(directory) + "/data.graph", q = std::string(directory) + "/query.graph";
    auto never = [] { return false; };
    write(d, {0,1,1,1,2}, {{0,1},{0,2},{0,4}});
    write(q, {0,1,1,1}, {{0,1},{0,2},{0,3}});
    {
        Graph data(false,false), query(false,false);
        data.loadGraphFromFile(d); query.loadGraphFromFile(q);
        std::vector<Vertex> mapping{0,0,0,0,0}, order{0,0,1,2,3};
        std::vector<bool> used(5,false); used[0] = true;
        LazyPruner forward(&query,&data,order,true,false,{true,false,false,0,1000});
        require(forward.check(1,mapping,used,never));
        LazyPruner hall(&query,&data,order,true,false,{true,true,false,0,1000});
        require(!hall.check(1,mapping,used,never) && hall.stats.hall_pruned == 1);
        LazyPruner limited(&query,&data,order,true,false,{true,true,true,5,1});
        require(limited.check(1,mapping,used,never) && limited.stats.budget_skips == 1);
        require(limited.stats.failure_inserts == 0);
        LazyPruner homo(&query,&data,order,true,true,{true,true,false,0,1000});
        require(homo.check(1,mapping,used,never));
    }
    write(d, {0,1,2,3,3}, {{0,1},{0,2},{1,3},{4,2}});
    write(q, {0,1,2}, {{0,1},{0,2},{1,2}});
    {
        Graph data(false,false), query(false,false);
        data.loadGraphFromFile(d); query.loadGraphFromFile(q);
        std::vector<Vertex> mapping{0,0,0,0}, order{0,0,1,2};
        std::vector<bool> used(5,false); used[0] = true;
        LazyPruner forward(&query,&data,order,true,false,{true,false,false,0,1000});
        require(forward.check(1,mapping,used,never));
        LazyPruner arc(&query,&data,order,true,false,{true,false,true,0,1000});
        require(!arc.check(1,mapping,used,never) && arc.stats.arc_pruned == 1);
        require(!arc.check(1,mapping,used,[] { return true; }));
    }
    write(d, {0,1,1}, {{1,1}});
    write(q, {0,1,1}, {{2,2}});
    {
        Graph data(false,false), query(false,false);
        data.loadGraphFromFile(d); query.loadGraphFromFile(q);
        std::vector<Vertex> mapping{0,0,1,0}, order{0,0,1,2};
        std::vector<bool> used{true,true,false};
        LazyPruner cache(&query,&data,order,true,false,{true,false,false,1,1000});
        require(!cache.check(2,mapping,used,never));
        require(!cache.check(2,mapping,used,never) && cache.stats.failure_hits == 1);
        mapping[2] = 2; used[1] = false; used[2] = true;
        require(cache.check(2,mapping,used,never)); // changed used set invalidates the failure
        require(cache.stats.failure_hits == 1 && cache.stats.peak_failure_entries == 1);
    }
    // An unrelated prefix binding may change without invalidating an empty domain.
    write(d, {0,1,1,2}, {{0,1},{0,2}});
    write(q, {0,1,2}, {{0,2}});
    {
        Graph data(false,false), query(false,false);
        data.loadGraphFromFile(d); query.loadGraphFromFile(q);
        std::vector<Vertex> mapping{0,0,1,0}, order{0,0,1,2};
        std::vector<bool> used{true,true,false,false};
        LazyPruner cache(&query,&data,order,true,false,{true,true,false,1,1000});
        require(!cache.check(2,mapping,used,never));
        mapping[2] = 2; used[1] = false; used[2] = true;
        require(!cache.check(2,mapping,used,never) && cache.stats.failure_hits == 1);
    }
    {
        SearchTaskQueue queue(0,2,true);
        std::vector<Vertex> mapping{0,9}; uint32_t end = 8;
        require(queue.donate(mapping,2,0,end,2,0) && end == 4);
        SearchTask task;
        require(queue.take(task,1));
        require(task.prefix == std::vector<Vertex>{9} && task.begin == 4 && task.end == 8);
        require(queue.stolen() == 1);
        queue.finish(); require(!queue.take(task,1));
    }
    std::remove(d.c_str()); std::remove(q.c_str()); rmdir(directory);
}
