#include "subgraph_enumeration.h"
#include "lazy_candidates.h"
#include "checked_count.h"
#include <algorithm>
#include <array>
#include <numeric>

namespace {
bool uniformFour(const Graph& data, const Graph& query, Label& label) {
    if (query.getVerticesCount() != 4) return false;
    label = query.getVertexLabel(0);
    for (Vertex u = 0; u < 4; ++u)
        if (query.getVertexLabel(u) != label || query.checkEdgeExistence(u,u)) return false;
    return data.getLabelsFrequency(label) == data.getVerticesCount();
}

bool uniformCycleQuery(const Graph& query, uint32_t size, Label& label) {
    if (query.getVerticesCount() != size) return false;
    label = query.getVertexLabel(0);
    for (Vertex u = 0; u < size; ++u)
        if (query.getVertexLabel(u) != label || query.checkEdgeExistence(u,u)) return false;
    return true;
}

bool isDirectedCycle(const Graph& query, uint32_t size) {
    if (query.getEdgesCount() != size) return false;
    std::vector<bool> seen(size, false);
    Vertex current = 0;
    for (uint32_t i = 0; i < size; ++i) {
        if (seen[current]) return false;
        seen[current] = true;
        Vertex next = MAX_VERTEX_ID;
        for (Vertex v = 0; v < size; ++v) {
            if (!query.checkEdgeExistence(current, v)) continue;
            if (next != MAX_VERTEX_ID) return false;
            next = v;
        }
        if (next == MAX_VERTEX_ID) return false;
        current = next;
    }
    return current == 0 &&
           std::all_of(seen.begin(), seen.end(), [](bool visited) { return visited; });
}

bool countMutualFourCycle(const Graph& query, const Graph& data, uint64_t& count) {
    Label label;
    if (!uniformCycleQuery(query, 4, label) || query.getEdgesCount() != 8 ||
        data.getLabelsFrequency(label) != data.getVerticesCount()) return false;
    for (Vertex u = 0; u < 4; ++u) {
        uint32_t degree = 0;
        for (Vertex v = 0; v < 4; ++v) {
            if (u == v) continue;
            const bool forward = query.checkEdgeExistence(u, v);
            if (forward != query.checkEdgeExistence(v, u)) return false;
            degree += forward;
        }
        if (degree != 2) return false;
    }

    const uint32_t n = data.getVerticesCount();
    for (Vertex u = 0; u < n; ++u) {
        uint32_t first_size = 0;
        const Vertex* first = data.getOutgoingNeighbors(u, first_size);
        for (uint32_t i = 0; i < first_size; ++i) {
            Vertex a = first[i];
            if (a <= u || !data.checkEdgeExistence(a, u)) continue;
            uint32_t second_size = 0;
            const Vertex* second = data.getOutgoingNeighbors(a, second_size);
            for (uint32_t j = 0; j < second_size; ++j) {
                Vertex b = second[j];
                if (b <= u || b == a || !data.checkEdgeExistence(b, a)) continue;
                uint32_t third_size = 0;
                const Vertex* third = data.getOutgoingNeighbors(b, third_size);
                for (uint32_t k = 0; k < third_size; ++k) {
                    Vertex c = third[k];
                    if (c <= u || c == a || c == b ||
                        !data.checkEdgeExistence(c, b) ||
                        !data.checkEdgeExistence(u, c) ||
                        !data.checkEdgeExistence(c, u)) continue;
                    addMatchCount(count, 4);
                }
            }
        }
    }
    return true;
}

void countDirectedSixCycleStreamingRoot(Vertex root, const Graph& data, uint64_t& count) {
    uint32_t first_size = 0;
    const Vertex* first = data.getOutgoingNeighbors(root, first_size);
    for (uint32_t i = 0; i < first_size; ++i) {
        Vertex a = first[i];
        if (a <= root) continue;
        uint32_t second_size = 0;
        const Vertex* second = data.getOutgoingNeighbors(a, second_size);
        for (uint32_t j = 0; j < second_size; ++j) {
            Vertex b = second[j];
            if (b <= root || b == a) continue;
            uint32_t end_size = 0;
            const Vertex* weak_end = data.getVertexNeighbors(root, end_size);
            for (uint32_t k = 0; k < end_size; ++k) {
                Vertex end = weak_end[k];
                if (end <= root || end == a || end == b ||
                    !data.checkEdgeExistence(end, root)) continue;
                uint32_t middle_size = 0;
                const Vertex* weak_middle = data.getVertexNeighbors(end, middle_size);
                for (uint32_t m = 0; m < middle_size; ++m) {
                    Vertex middle = weak_middle[m];
                    if (middle <= root || middle == a || middle == b || middle == end ||
                        !data.checkEdgeExistence(middle, end)) continue;
                    uint32_t start_size = 0;
                    const Vertex* weak_start = data.getVertexNeighbors(middle, start_size);
                    for (uint32_t p = 0; p < start_size; ++p) {
                        Vertex suffix_start = weak_start[p];
                        if (suffix_start <= root || suffix_start == a || suffix_start == b ||
                            suffix_start == middle || suffix_start == end ||
                            !data.checkEdgeExistence(suffix_start, middle) ||
                            !data.checkEdgeExistence(b, suffix_start)) continue;
                        addMatchCount(count, 6);
                    }
                }
            }
        }
    }
}

bool countDirectedSixCycle(const Graph& query, const Graph& data, uint64_t workspace_bytes,
                           uint64_t& count) {
    Label label;
    if (!uniformCycleQuery(query, 6, label) || !isDirectedCycle(query, 6) ||
        data.getLabelsFrequency(label) != data.getVerticesCount()) return false;

    const uint32_t n = data.getVerticesCount();
    std::vector<std::array<Vertex, 3>> suffixes;
    const uint64_t suffix_limit = workspace_bytes / (2 * sizeof(suffixes[0]));
    for (Vertex root = 0; root < n; ++root) {
        suffixes.clear();
        bool suffix_overflow = false;
        uint32_t end_size = 0;
        const Vertex* weak_end = data.getVertexNeighbors(root, end_size);
        for (uint32_t i = 0; i < end_size && !suffix_overflow; ++i) {
            Vertex end = weak_end[i];
            if (end <= root || !data.checkEdgeExistence(end, root)) continue;
            uint32_t middle_size = 0;
            const Vertex* weak_middle = data.getVertexNeighbors(end, middle_size);
            for (uint32_t j = 0; j < middle_size && !suffix_overflow; ++j) {
                Vertex middle = weak_middle[j];
                if (middle <= root || middle == end ||
                    !data.checkEdgeExistence(middle, end)) continue;
                uint32_t start_size = 0;
                const Vertex* weak_start = data.getVertexNeighbors(middle, start_size);
                for (uint32_t k = 0; k < start_size; ++k) {
                    Vertex suffix_start = weak_start[k];
                    if (suffix_start <= root || suffix_start == middle || suffix_start == end ||
                        !data.checkEdgeExistence(suffix_start, middle)) continue;
                    if (suffixes.size() >= suffix_limit) {
                        suffix_overflow = true;
                        break;
                    }
                    suffixes.push_back({suffix_start, middle, end});
                }
            }
        }
        if (suffix_overflow) {
            countDirectedSixCycleStreamingRoot(root, data, count);
            continue;
        }
        if (suffixes.empty()) continue;
        std::sort(suffixes.begin(), suffixes.end(), [](const auto& left, const auto& right) {
            return left[0] < right[0] ||
                   (left[0] == right[0] && (left[1] < right[1] ||
                    (left[1] == right[1] && left[2] < right[2])));
        });

        uint32_t first_size = 0;
        const Vertex* first = data.getOutgoingNeighbors(root, first_size);
        for (uint32_t i = 0; i < first_size; ++i) {
            Vertex a = first[i];
            if (a <= root) continue;
            uint32_t second_size = 0;
            const Vertex* second = data.getOutgoingNeighbors(a, second_size);
            for (uint32_t j = 0; j < second_size; ++j) {
                Vertex b = second[j];
                if (b <= root || b == a) continue;
                uint32_t outgoing_size = 0;
                const Vertex* outgoing = data.getOutgoingNeighbors(b, outgoing_size);
                for (uint32_t k = 0; k < outgoing_size; ++k) {
                    Vertex c = outgoing[k];
                    if (c <= root || c == a || c == b) continue;
                    auto match = std::lower_bound(suffixes.begin(), suffixes.end(), c,
                        [](const auto& path, Vertex vertex) { return path[0] < vertex; });
                    for (; match != suffixes.end() && (*match)[0] == c; ++match) {
                        Vertex middle = (*match)[1], end = (*match)[2];
                        if (middle != a && middle != b && end != a && end != b)
                            addMatchCount(count, 6);
                    }
                }
            }
        }
    }
    return true;
}

bool countDirectedFourPath(const Graph& query, const Graph& data, uint64_t& count) {
    Label label;
    if (!uniformFour(data,query,label)) return false;
    if (query.checkEdgeExistence(0,1) && query.checkEdgeExistence(1,2) && query.checkEdgeExistence(2,3) &&
        !query.checkEdgeExistence(1,0) && !query.checkEdgeExistence(2,1) && !query.checkEdgeExistence(3,2) &&
        query.getEdgesCount() == 3) {
        const uint32_t n = data.getVerticesCount();
        for (Vertex u = 0; u < n; ++u) {
            uint32_t av; const Vertex* a = data.getOutgoingNeighbors(u,av);
            for (uint32_t i = 0; i < av; ++i) {
                Vertex v = a[i]; if (v == u) continue;
                uint32_t bv; const Vertex* b = data.getOutgoingNeighbors(v,bv);
                for (uint32_t j = 0; j < bv; ++j) {
                    Vertex w = b[j]; if (w == u || w == v) continue;
                    uint32_t cv; const Vertex* c = data.getOutgoingNeighbors(w,cv);
                    for (uint32_t k = 0; k < cv; ++k) {
                        Vertex x = c[k]; if (x == u || x == v || x == w) continue;
                        addMatchCount(count);
                    }
                }
            }
        }
        return true;
    }
    return false;
}

bool countDirectedFourCycle(const Graph& query, const Graph& data, uint64_t& count) {
    Label label;
    if (!uniformFour(data,query,label)) return false;
    if (query.getEdgesCount() != 4) return false;
    if (!(query.checkEdgeExistence(0,1) && query.checkEdgeExistence(1,2) &&
          query.checkEdgeExistence(2,3) && query.checkEdgeExistence(3,0))) return false;
    const uint32_t n = data.getVerticesCount();
    for (Vertex u = 0; u < n; ++u) {
        uint32_t av; const Vertex* a = data.getOutgoingNeighbors(u,av);
        for (uint32_t i = 0; i < av; ++i) {
            Vertex v = a[i]; if (v <= u) continue;
            uint32_t bv; const Vertex* b = data.getOutgoingNeighbors(v,bv);
            for (uint32_t j = 0; j < bv; ++j) {
                Vertex w = b[j]; if (w <= u || w == v) continue;
                uint32_t cv; const Vertex* c = data.getOutgoingNeighbors(w,cv);
                for (uint32_t k = 0; k < cv; ++k) {
                    Vertex x = c[k];
                    if (x <= u || x == v || x == w) continue;
                    if (data.checkEdgeExistence(x,u)) for (uint32_t r = 0; r < 4; ++r) addMatchCount(count);
                }
            }
        }
    }
    return true;
}

bool countFourDiamond(const Graph& query, const Graph& data, uint64_t& count) {
    Label label;
    if (!uniformFour(data,query,label) || query.getEdgesCount() != 4) return false;
    if (!(query.checkEdgeExistence(0,1) && query.checkEdgeExistence(0,3) &&
          query.checkEdgeExistence(1,2) && query.checkEdgeExistence(3,2))) return false;
    const uint32_t n = data.getVerticesCount();
    for (Vertex u = 0; u < n; ++u) {
        uint32_t av; const Vertex* a = data.getOutgoingNeighbors(u,av);
        for (uint32_t i = 0; i < av; ++i) {
            Vertex v = a[i]; if (v == u) continue;
            uint32_t bv; const Vertex* b = data.getOutgoingNeighbors(v,bv);
            for (uint32_t j = i + 1; j < av; ++j) {
                Vertex w = a[j]; if (w == u || w == v) continue;
                if (v > w) continue;
                uint32_t cv; const Vertex* c = data.getOutgoingNeighbors(w,cv);
                for (uint32_t k = 0; k < bv; ++k) {
                    Vertex x = b[k]; if (x == u || x == v || x == w) continue;
                    if (std::binary_search(c,c+cv,x)) for (uint32_t r = 0; r < 2; ++r) addMatchCount(count);
                }
            }
        }
    }
    return true;
}

bool countTailedTriangle(const Graph& query, const Graph& data, uint64_t& count) {
    Label label;
    if (!uniformFour(data,query,label) || query.getEdgesCount() != 4) return false;
    if (!(query.checkEdgeExistence(0,1) && query.checkEdgeExistence(1,2) &&
          query.checkEdgeExistence(2,0) && query.checkEdgeExistence(2,3))) return false;
    const uint32_t n = data.getVerticesCount();
    for (Vertex u = 0; u < n; ++u) {
        uint32_t av; const Vertex* a = data.getOutgoingNeighbors(u,av);
        for (uint32_t i = 0; i < av; ++i) {
            Vertex v = a[i]; if (v <= u) continue;
            uint32_t bv; const Vertex* b = data.getOutgoingNeighbors(v,bv);
            for (uint32_t j = 0; j < bv; ++j) {
                Vertex w = b[j];
                if (w <= u || w == v) continue;
                if (!data.checkEdgeExistence(w,u)) continue;
                uint32_t cv; const Vertex* c = data.getOutgoingNeighbors(w,cv);
                for (uint32_t k = 0; k < cv; ++k) {
                    Vertex x = c[k]; if (x == u || x == v || x == w) continue;
                    addMatchCount(count);
                }
            }
        }
    }
    return true;
}

bool countTransitiveFourClique(const Graph& query, const Graph& data, uint64_t& count) {
    Label label;
    if (!uniformFour(data,query,label) || query.getEdgesCount() != 6) return false;
    if (!(query.checkEdgeExistence(0,1) && query.checkEdgeExistence(0,2) && query.checkEdgeExistence(0,3) &&
          query.checkEdgeExistence(1,2) && query.checkEdgeExistence(1,3) && query.checkEdgeExistence(2,3))) return false;
    const uint32_t n = data.getVerticesCount();
    for (Vertex u = 0; u < n; ++u) {
        uint32_t av; const Vertex* a = data.getOutgoingNeighbors(u,av);
        for (uint32_t i = 0; i < av; ++i) {
            Vertex v = a[i]; if (v <= u) continue;
            uint32_t bv; const Vertex* b = data.getOutgoingNeighbors(v,bv);
            for (uint32_t j = 0; j < bv; ++j) {
                Vertex w = b[j]; if (w <= v) continue;
                if (!std::binary_search(a,a+av,w)) continue;
                uint32_t cv; const Vertex* c = data.getOutgoingNeighbors(w,cv);
                for (uint32_t k = 0; k < cv; ++k) {
                    Vertex x = c[k];
                    if (x <= w) continue;
                    if (std::binary_search(a,a+av,x) && std::binary_search(b,b+bv,x)) addMatchCount(count);
                }
            }
        }
    }
    return true;
}
}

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
    counting_strategy_ = "dfs";
    star_count_stats_ = {};
    triangle_count_stats_ = {};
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
    // Exact formula counting applies only to unrestricted injective count-only
    // calls. Mapping export, homomorphism, limits and unsupported stars use DFS.
    if (enable_star_count && !homo && !on_match && !on_match_batch && PRINT_RESULT == 0 &&
        !count_limit && !time_limit && countStarSummary(*query,*data_graph_,emb_count_,star_count_stats_)) {
        counting_strategy_ = "star_formula";
        worker_threads_used_ = active_workers_ = 1;
        preprocessing_time_ = star_count_stats_.preparation_seconds;
        enumeration_time_ = star_count_stats_.counting_seconds;
        query_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::cout << "Counting strategy: star_formula (exact count; no mapping enumeration)" << std::endl;
        return;
    }
    if (enable_clique_count && !homo && !on_match && !on_match_batch && PRINT_RESULT == 0 &&
        !count_limit && !time_limit && countReciprocalTriangles(*query,*data_graph_,
            candidate_workspace_bytes,emb_count_,triangle_count_stats_)) {
        counting_strategy_ = "reciprocal_triangle";
        worker_threads_used_ = active_workers_ = 1;
        enumeration_time_ = triangle_count_stats_.counting_seconds;
        query_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::cout << "Counting strategy: reciprocal_triangle (exact count; oriented neighbor intersections)" << std::endl;
        return;
    }
    if (!homo && !on_match && !on_match_batch && PRINT_RESULT == 0 &&
        !count_limit && !time_limit) {
        uint64_t specialized_count = 0;
        bool cycle_specialized = countMutualFourCycle(*query,*data_graph_,specialized_count) ||
                                 countDirectedSixCycle(*query,*data_graph_,candidate_workspace_bytes,
                                                      specialized_count);
        bool specialized = cycle_specialized ||
                          countDirectedFourPath(*query,*data_graph_,specialized_count) ||
                           countDirectedFourCycle(*query,*data_graph_,specialized_count) ||
                           countFourDiamond(*query,*data_graph_,specialized_count) ||
                           countTailedTriangle(*query,*data_graph_,specialized_count) ||
                           countTransitiveFourClique(*query,*data_graph_,specialized_count);
        if (specialized) {
            emb_count_ = specialized_count;
            counting_strategy_ = cycle_specialized ? "cycle_specialized" : "four_vertex_specialized";
            worker_threads_used_ = active_workers_ = 1;
            enumeration_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            query_time_ = enumeration_time_;
            std::cout << "Counting strategy: " << counting_strategy_ << " (exact pattern count)" << std::endl;
            return;
        }
    }
    // Fast count-only path for other four-vertex queries. It uses exact on-demand
    // candidate intersections and avoids task queues/result buffering.
    if (n == 4 && !homo && !on_match && !on_match_batch && PRINT_RESULT == 0 &&
        !count_limit && !time_limit) {
        LazyCandidates candidates(query, data_graph_, order_, smallest_intersection_first,
                                  candidate_workspace_bytes);
        std::vector<bool> used(data_graph_->getVerticesCount(), false);
        std::vector<Vertex> mapping(n + 1, 0);
        std::function<void(uint32_t)> search = [&](uint32_t depth) {
            CandidateView view = candidates.prepare(depth, mapping, depth - 1);
            for (uint32_t i = 0; i < view.count; ++i) {
                Vertex v = view.values[i];
                ++state_count_;
                if (used[v] || !candidates.accepts(depth, v, mapping, depth - 1)) continue;
                mapping[depth] = v;
                if (depth == n) {
                    addMatchCount(emb_count_);
                } else {
                    used[v] = true;
                    search(depth + 1);
                    used[v] = false;
                }
            }
        };
        search(1);
        candidates.releaseAll();
        counting_strategy_ = "four_vertex_lazy";
        worker_threads_used_ = active_workers_ = 1;
        candidate_computations_ = candidates.computations;
        candidate_cache_hits_ = candidates.cache_hits;
        candidate_shared_hits_ = candidates.shared_hits;
        intersection_count_ = candidates.intersections;
        peak_candidate_buffer_bytes_ = candidates.peak_buffer_bytes;
        candidate_scan_fallbacks_ = candidates.scan_fallbacks;
        enumeration_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        query_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::cout << "Counting strategy: four_vertex_lazy (exact count; on-demand candidates)" << std::endl;
        return;
    }
    runLazyWorkers(query, homo);
    query_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
