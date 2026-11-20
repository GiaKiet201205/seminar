#include "subgraph_enumeration.h"
#include "lazy_candidates.h"
#include <algorithm>
#include <numeric>

void SubgraphEnum::matchLazy(Graph* query, std::optional<uint64_t> count_limit,
                            std::optional<uint32_t> time_limit, bool homo) {
    query_graph_ = query;
    count_limit_ = count_limit;
    time_limit_ = time_limit;
    const auto start = std::chrono::steady_clock::now();
    worker_threads_used_ = active_workers_ = 0;
    tasks_created_ = tasks_processed_ = tasks_completed_ = tasks_split_ = peak_queued_tasks_ = result_batches_ = 0;
    emb_count_ = state_count_ = intersection_count_ = 0;
    timed_out_ = false;
    equivalence_cache_ = nullptr;
    equivalence_groups_ = compressed_ = compressed_neq_ = 0;
    equivalence_pruned_prefixes_ = equivalence_expanded_matches_ = 0;
    candidate_computations_ = candidate_cache_hits_ = candidate_shared_hits_ = 0;
    dfs_candidate_computations_ = dfs_candidate_cache_hits_ = forward_candidate_computations_ = 0;
    peak_candidate_buffer_bytes_ = 0;
    forward_checks_ = forward_pruned_ = forward_candidate_visits_ = 0;
    filter_pruned_ = forward_domain_handoffs_ = forward_domain_values_reused_ = 0;
    forward_intersections_ = forward_cache_hits_ = 0;
    pruning_stats_ = {};
    dfs_variables_ = 0;
    candidate_scan_fallbacks_ = 0;
    stolen_tasks_ = queue_wait_ns_ = 0;
    query_time_ = enumeration_time_ = preprocessing_time_ = ordering_time_ = order_adjust_time_ = 0;
    peak_memory_ = 0;
    matches_.clear();
    leaf_states_counter_.assign(20, 0);
    const uint32_t n = query->getVerticesCount();
    dfs_frames_by_depth_.assign(n+1,0); dfs_states_by_depth_.assign(n+1,0);
    dfs_bindings_by_depth_.assign(n+1,0);
    dfs_computations_by_depth_.assign(n+1,0); dfs_hits_by_depth_.assign(n+1,0);
    forward_computations_by_depth_.assign(n+1,0); forward_hits_by_depth_.assign(n+1,0);
    const auto ordering_start = std::chrono::steady_clock::now();
    std::vector<bool> selected(n, false);
    order_.assign(1, 0); // Existing successor-equivalence and output APIs use padded depths.
    order_index_.assign(n, 0);
    for (uint32_t depth = 1; depth <= n; ++depth) {
        Vertex best = MAX_VERTEX_ID;
        uint32_t best_back = 0, best_frequency = 0, best_degree = 0;
        for (Vertex u = 0; u < n; ++u) {
            if (selected[u]) continue;
            uint32_t back = 0, count;
            const Vertex* neighbors = query->getVertexNeighbors(u, count);
            for (uint32_t j = 0; j < count; ++j) back += selected[neighbors[j]];
            uint32_t frequency = data_graph_->getLabelsFrequency(query->getVertexLabel(u));
            uint32_t degree = query->getVertexDegree(u);
            if (best == MAX_VERTEX_ID || back > best_back ||
                (back == best_back && frequency < best_frequency) ||
                (back == best_back && frequency == best_frequency && degree > best_degree)) {
                best = u; best_back = back; best_frequency = frequency; best_degree = degree;
            }
        }
        selected[best] = true;
        order_index_[best] = depth;
        order_.push_back(best);
    }
    if (enable_successor_equivalence) {
        SuccessorEquivalentCache::groupTwins(query, order_);
        for (uint32_t d = 1; d <= n; ++d) order_index_[order_[d]] = d;
    }
    ordering_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - ordering_start).count();
    bool impossible = !homo && (n > data_graph_->getVerticesCount() ||
                               query->getGraphMaxDegree() > data_graph_->getGraphMaxDegree());
    for (Vertex u = 0; u < n; ++u)
        impossible |= data_graph_->getLabelsFrequency(query->getVertexLabel(u)) == 0;
    if (impossible) {
        query_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        return;
    }
    if (count_limit && *count_limit == 0) {
        query_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        return;
    }
    if (time_limit && *time_limit == 0) {
        timed_out_ = true;
        query_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        return;
    }
    runLazyWorkers(query, homo);
    query_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
