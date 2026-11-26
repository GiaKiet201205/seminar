#pragma once
#include <queue>
#include <functional>
#include <chrono>
#include <optional>
#include "../graph/graph.h"
#include "../configuration/config.h"
#include "preprocessor.h"
#include "trie_encoder.h"
#include "query_plan_generator.h"

#include "candidates_recorder.h"
#include "containment_filter.h"

#include "successor_equivalent_cache.h"
#include "lazy_pruner.h"
#include "star_counter.h"
#include "triangle_counter.h"

#if PRINT_MEM_INFO == 1
#include <thread>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <sys/time.h>
#include <unistd.h>

#define VMRSS_LINE 22
#define PROCESS_ITEM 14

inline int GetCurrentPid();

inline float GetMemoryUsage(int pid);

void thread_get_mem_info(float& peak_memory, bool& stop);
#endif

enum LeafStateType{
    CD_STATE, FD_STATE, FAILINGSET_STATE
};

class SubgraphEnum{
public:
    Graph* data_graph_;
    Graph* query_graph_;
    vector<Vertex> order_;
    vector<Vertex> order_index_;

    std::optional<uint32_t> time_limit_; // nullopt disables the deadline

    // enumeration metrics
    uint64_t emb_count_;
    bool timed_out_ = false;
    std::function<void(const std::vector<Vertex>&)> on_match;
    // Batch rows are in query-vertex order; this callback may run concurrently.
    std::function<void(const Vertex*, size_t, size_t)> on_match_batch;
    long long state_count_;
    double enumeration_time_;
    double preprocessing_time_;
    double order_adjust_time_;
    double ordering_time_;
    double query_time_;
    float peak_memory_;
    vector<vector<Vertex>> matches_;

    uint64_t intersection_count_ = 0;

    uint32_t worker_threads = 1;
    uint32_t split_threshold = 256;
    uint32_t result_buffer_rows = 256;
    uint64_t candidate_workspace_bytes = 32 * 1024 * 1024;
    uint64_t candidate_scan_fallbacks_ = 0;
    uint32_t worker_threads_used_ = 0, active_workers_ = 0;
    uint64_t tasks_created_ = 0, tasks_processed_ = 0, tasks_completed_ = 0;
    uint64_t tasks_split_ = 0, peak_queued_tasks_ = 0, result_batches_ = 0;
    bool use_lazy_candidates = true;
    bool enable_star_count = true, enable_clique_count = true;
    const char* counting_strategy_ = "dfs";
    StarCountStats star_count_stats_;
    TriangleCountStats triangle_count_stats_;
    bool smallest_intersection_first = true;
    bool enable_forward_check = false;
    bool enable_hall_check = false, enable_arc_check = false, enable_containment_check = false;
    uint32_t arc_max_depth = 3, dfs_variables_ = 0;
    bool adaptive_failure = true;
    uint32_t failure_cache_capacity = 0, filter_budget = 8192;
    LazyPruningStats pruning_stats_;
    bool work_stealing = false;
    uint64_t stolen_tasks_ = 0, queue_wait_ns_ = 0;
    uint64_t forward_checks_ = 0, forward_pruned_ = 0, forward_candidate_visits_ = 0;
    uint64_t filter_pruned_ = 0;
    uint64_t forward_domain_handoffs_ = 0, forward_domain_values_reused_ = 0;
    std::vector<uint64_t> dfs_frames_by_depth_, dfs_states_by_depth_, dfs_bindings_by_depth_;
    uint64_t forward_intersections_ = 0, forward_cache_hits_ = 0;
    uint64_t candidate_computations_ = 0, candidate_cache_hits_ = 0, candidate_shared_hits_ = 0;
    uint64_t peak_candidate_buffer_bytes_ = 0;
    uint64_t dfs_candidate_computations_ = 0, dfs_candidate_cache_hits_ = 0;
    uint64_t forward_candidate_computations_ = 0;
    std::vector<uint64_t> dfs_computations_by_depth_, dfs_hits_by_depth_;
    std::vector<uint64_t> forward_computations_by_depth_, forward_hits_by_depth_;
    bool enable_successor_equivalence = SUCCESSOR_EQUIVALENT_SET == 1;
    uint32_t equivalence_groups_ = 0;
    uint64_t equivalence_pruned_prefixes_ = 0;
    uint64_t equivalence_expanded_matches_ = 0;
    uint32_t compressed_;
    uint32_t compressed_neq_;

    vector<uint64_t> leaf_states_counter_;
    vector<uint64_t> leaf_states_depth_;

    SubgraphEnum(Graph* data_graph);

    void match(Graph* query_graph, string ordering_method, std::optional<uint64_t> count_limit = std::nullopt, std::optional<uint32_t> time_limit = std::nullopt);

    void match_homo(Graph* query_graph, string ordering_method, std::optional<uint64_t> count_limit = std::nullopt, std::optional<uint32_t> time_limit = std::nullopt);

private:
    catalog* storage_;
    preprocessor* pp_;
    uint32_t query_vertex_count_, data_vertex_count_;

    bool stop_;
    std::chrono::steady_clock::time_point deadline_;
    std::vector<Vertex> output_mapping_;
    std::optional<uint64_t> count_limit_;
    bool countLimitReached() const;
    bool timeExpired();
    void emitMatch(const std::vector<Vertex>& mapping);
    bool recordMatch();
    SuccessorEquivalentCache* equivalence_cache_ = nullptr;

    vector<bitset<MAX_QUERY_SIZE>> ancestors_depth_;
    vector<vector<uint32_t>> successor_neighbors_in_depth_;
    vector<vector<uint32_t>> predecessor_neighbors_in_depth_;

    CandidatesHistoryStack* history_candidates_;
    vector<vector<pair<Vertex*, uint32_t>>> candidates_stack_;
    vector<vector<Vertex>> searching_candidates_;
    Vertex* candidates_offset_;
    vector<Vertex> embedding_depth_;
    Vertex* visited_query_depth_;
    bool* find_matches_;

    vector<vector<bitset<MAX_QUERY_SIZE>>> parent_failing_set_map_;
    bitset<MAX_QUERY_SIZE> check_neighbor_conflict_;
    vector<vector<vector<Vertex>>> unmatched_group;
    vector<vector<vector<Vertex>>> matched_group;
    vector<Vertex> conflict_checking_order;

    bool check_conflict(uint32_t cur_depth);
    bool find_conflict(uint32_t cur_depth, uint32_t depth);
    vector<unordered_map<Label, vector<uint32_t>>> same_label_vertices_;
    unordered_set<Vertex> used_set_;
    unordered_map<Vertex, Vertex> reverse_match_;
    vector<vector<bitset<MAX_QUERY_SIZE>>> failing_set_stack_;
    vector<uint32_t> conflict_vec_;

    void runLazyWorkers(Graph* query, bool homo);
    void matchLazy(Graph* query, std::optional<uint64_t> count_limit,
                   std::optional<uint32_t> time_limit, bool homo = false);
    bool matchWithoutConnectedPlan(Graph* query_graph, std::optional<uint64_t> count_limit, std::optional<uint32_t> time_limit, bool homo = false);

    void initialization();

    void order_adjustment();

};
