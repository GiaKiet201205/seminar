#include "subgraph_enumeration.h"
#include "lazy_candidates.h"
#include "parallel_work_queue.h"
#include "checked_count.h"
#include <atomic>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {
enum class StopReason { running, count, time, failure };
struct alignas(64) Worker {
    std::vector<Vertex> embedding;
    std::vector<bool> used;
    LazyCandidates candidates;
    std::unique_ptr<LazyPruner> pruner;
    SuccessorEquivalentCache equivalence;
    std::vector<Vertex> rows;
    std::vector<uint8_t> expanded;
    size_t buffered = 0;
    uint64_t states = 0, processed = 0, completed = 0, batches = 0, exported_expanded = 0;
    uint64_t queue_wait_ns = 0, domain_handoffs = 0, domain_values_reused = 0;
    std::vector<uint64_t> frames_by_depth, states_by_depth, bindings_by_depth;
    Worker(Graph* query, Graph* data, const std::vector<Vertex>& order, bool size_first,
           const SuccessorEquivalentCache& plan, uint32_t buffer_rows, uint64_t workspace,
           bool materialize) : embedding(order.size(), 0),
        used(data->getVerticesCount(), false), candidates(query, data, order, size_first, workspace),
        equivalence(plan) {
        frames_by_depth.assign(order.size(),0); states_by_depth.assign(order.size(),0);
        bindings_by_depth.assign(order.size(),0);
        if (materialize) rows.reserve(size_t(buffer_rows) * query->getVerticesCount());
        expanded.reserve(buffer_rows);
    }
};
}

void SubgraphEnum::runLazyWorkers(Graph* query, bool homo) {
    if (!worker_threads || split_threshold < 2 || !result_buffer_rows)
        throw std::runtime_error("Invalid worker, split threshold or result buffer configuration");
    const uint32_t n = query->getVerticesCount();
    const uint32_t threads = n ? worker_threads : 1;
    const auto prepare_start = std::chrono::steady_clock::now();
    std::vector<std::unique_ptr<Worker>> workers;
    workers.reserve(threads);
    SuccessorEquivalentCache equivalence_plan(order_, query, data_graph_, enable_successor_equivalence, true);
    LazyPruningOptions pruning{enable_forward_check, enable_hall_check, enable_arc_check,
                               failure_cache_capacity, filter_budget};
    pruning.arc_max_depth = arc_max_depth;
    pruning.containment = enable_containment_check;
    pruning.adaptive_failure = adaptive_failure;
    uint64_t worker_workspace = candidate_workspace_bytes / threads;
    uint64_t dfs_workspace = pruning.enabled() ? worker_workspace / 2 : worker_workspace;
    pruning.workspace_bytes = worker_workspace - dfs_workspace;
    const bool materialize = bool(on_match) || bool(on_match_batch) || PRINT_RESULT == 1;
    // Prepare incoming CSR and every worker context serially before shared reads.
    for (uint32_t i = 0; i < threads; ++i)
        workers.emplace_back(new Worker(query, data_graph_, order_, smallest_intersection_first,
                                        equivalence_plan, result_buffer_rows, dfs_workspace, materialize));
    if (pruning.enabled()) {
        if (!filter_budget) throw std::runtime_error("Filter budget must be positive");
        for (auto& worker : workers)
            worker->pruner.reset(new LazyPruner(query, data_graph_, order_, smallest_intersection_first, homo, pruning));
    }
    worker_threads_used_ = threads;
    dfs_variables_ = 0;
    for (uint32_t d = 1; d <= n; ++d) {
        ++dfs_variables_;
        d = equivalence_plan.blockEnd(d);
    }
    equivalence_groups_ = workers.front()->equivalence.groupCount();
    compressed_ = workers.front()->equivalence.compressedVertices();
    std::cout << "Worker threads: " << threads << ", result buffer rows/worker: " << result_buffer_rows << '\n'
              << "Successor equivalence groups: " << equivalence_groups_ << std::endl;
    preprocessing_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - prepare_start).count();
    uint32_t roots = 1;
    if (n) data_graph_->getVerticesByLabel(query->getVertexLabel(order_[1]), roots);
    SearchTaskQueue queue(roots, threads, work_stealing);
    const auto enumeration_start = std::chrono::steady_clock::now();
    if (time_limit_) deadline_ = enumeration_start + std::chrono::seconds(*time_limit_);
    alignas(64) std::atomic<StopReason> reason{StopReason::running};
    std::atomic<bool> failed{false};
    alignas(64) std::atomic<uint64_t> reserved{0};
    std::mutex failure_mutex, callback_mutex;
    std::exception_ptr failure;
    auto stop = [&](StopReason why) {
        StopReason expected = StopReason::running;
        if (reason.compare_exchange_strong(expected, why)) queue.cancel();
    };
    auto cancelled = [&] {
        if (reason.load(std::memory_order_relaxed) != StopReason::running) return true;
        if (count_limit_ && reserved.load(std::memory_order_relaxed) >= *count_limit_) {
            stop(StopReason::count);
            return true;
        }
        if (time_limit_ && std::chrono::steady_clock::now() >= deadline_) {
            stop(StopReason::time);
            return true;
        }
        return false;
    };
    auto record_failure = [&] {
        {
            std::lock_guard<std::mutex> lock(failure_mutex);
            if (!failure) failure = std::current_exception();
        }
        failed.store(true);
        stop(StopReason::failure);
    };
    // Reserve whole batches atomically, so finite limits cannot be exceeded.
    auto reserve_rows = [&](size_t requested) -> size_t {
        if (failed.load()) return 0;
        uint64_t take = reserveMatchCount(reserved, requested, count_limit_);
        if (count_limit_ && reserved.load(std::memory_order_relaxed) >= *count_limit_)
            stop(StopReason::count);
        return take;
    };
    auto run_worker = [&](uint32_t id) {
        Worker& worker = *workers[id];
        auto flush = [&] {
            if (!worker.buffered) return;
            size_t take = reserve_rows(worker.buffered);
            if (take) {
                if (on_match_batch) {
                    on_match_batch(worker.rows.data(), take, n);
                } else if (on_match) {
                    // Preserve the serial callback contract for C++ API consumers.
                    std::lock_guard<std::mutex> lock(callback_mutex);
                    std::vector<Vertex> mapping(n);
                    for (size_t row = 0; row < take; ++row) {
                        for (uint32_t u = 0; u < n; ++u) mapping[u] = worker.rows[row * n + u];
                        on_match(mapping);
                    }
                }
#if PRINT_RESULT == 1
                {
                    std::lock_guard<std::mutex> lock(callback_mutex);
                    for (size_t row = 0; row < take; ++row) {
                        std::vector<Vertex> mapping(n + 1, 0);
                        for (uint32_t depth = 1; depth <= n; ++depth) {
                            mapping[depth] = worker.rows[row * n + order_[depth]];
                            std::cout << mapping[depth] << " ";
                        }
                        std::cout << std::endl;
                        matches_.push_back(std::move(mapping));
                    }
                }
#endif
                worker.exported_expanded += std::count(worker.expanded.begin(), worker.expanded.begin() + take, uint8_t(1));
                ++worker.batches;
            }
            worker.rows.clear();
            worker.expanded.clear();
            worker.buffered = 0;
        };
        auto emit = [&](const std::vector<Vertex>& mapping) {
            if (cancelled()) return false;
            if (materialize) {
                size_t offset = worker.rows.size();
                worker.rows.resize(offset + n);
                for (uint32_t depth = 1; depth <= n; ++depth)
                    worker.rows[offset + order_[depth]] = mapping[depth];
            }
            worker.expanded.push_back(worker.equivalence.groupCount() && mapping != worker.embedding);
            ++worker.buffered;
            if (worker.buffered >= result_buffer_rows) flush();
            return !cancelled();
        };
        auto forward_check = [&](uint32_t depth) {
            return !worker.pruner || worker.pruner->check(depth, worker.embedding, worker.used, cancelled);
        };
        std::function<bool(uint32_t, uint32_t, uint32_t)> search =
                [&](uint32_t depth, uint32_t begin, uint32_t requested_end) {
            if (cancelled()) return false;
            if (depth > n) return worker.equivalence.expand(worker.embedding, emit, cancelled);
            ++worker.frames_by_depth[depth];
            // Keep original candidate indices for donated ranges. Reduced
            // lookahead domains filter membership without changing those indices.
            std::vector<Vertex> reduced = worker.pruner ? worker.pruner->takeDomain(depth) : std::vector<Vertex>{};
            struct RecycleTerminal {
                LazyPruner* pruner;
                uint32_t depth;
                std::vector<Vertex>& domain;
                ~RecycleTerminal() { if (pruner) pruner->recycleTerminalDomain(depth,domain); }
            } recycle{worker.pruner.get(),depth,reduced};
            // Only serial, unrestricted calls may replace the original view:
            // donated parallel ranges must keep their original candidate indices.
            const bool direct_domain = threads == 1 && begin == 0 &&
                requested_end == std::numeric_limits<uint32_t>::max() && !reduced.empty();
            auto retained = [&](Vertex v) {
                return direct_domain || reduced.empty() || std::binary_search(reduced.begin(),reduced.end(),v);
            };
            Vertex u = order_[depth];
            CandidateView view;
            if (direct_domain) {
                view = {reduced.data(), uint32_t(reduced.size()), true};
                ++worker.domain_handoffs;
                worker.domain_values_reused += reduced.size();
            } else view = worker.candidates.prepare(depth, worker.embedding);
            uint32_t end = requested_end == std::numeric_limits<uint32_t>::max() ? view.count : requested_end;
            if (begin > end || end > view.count) throw std::logic_error("Invalid donated DFS candidate range");
            const uint32_t block_end = worker.equivalence.blockEnd(depth);
            if (block_end > depth) {
                // One DFS variable is a sorted k-subset (multiset for homomorphisms).
                // Stream its values; never store the combinatorial domain.
                std::function<bool(uint32_t,uint32_t)> subsets = [&](uint32_t slot, uint32_t first) {
                    if (cancelled()) return false;
                    if (slot > block_end) {
                        return forward_check(block_end)
                            ? search(block_end + 1, 0, std::numeric_limits<uint32_t>::max()) : !cancelled();
                    }
                    for (uint32_t i = first; i < (slot == depth ? end : view.count); ++i) {
                        if (slot == depth && threads > 1 && (i - first) % 64 == 0)
                            while (queue.donate(worker.embedding,depth,i,end,split_threshold,id)) {}
                        if (cancelled()) return false;
                        if (!homo && view.count - i < block_end - slot + 1) break;
                        Vertex v = view.values[i];
                        if (!retained(v)) continue;
                        ++worker.states;
                        ++worker.states_by_depth[slot];
                        if ((!view.exact && !worker.candidates.accepts(depth,v,worker.embedding)) ||
                            (!homo && (worker.used[v] || data_graph_->getVertexDegree(v) < query->getVertexDegree(u))) ||
                            (query->checkEdgeExistence(u,u) && !data_graph_->checkEdgeExistence(v,v))) continue;
                        bool valid = true;
                        for (uint32_t d = depth; d < slot; ++d) {
                            if ((query->checkEdgeExistence(order_[d],order_[slot]) &&
                                 !data_graph_->checkEdgeExistence(worker.embedding[d],v)) ||
                                (query->checkEdgeExistence(order_[slot],order_[d]) &&
                                 !data_graph_->checkEdgeExistence(v,worker.embedding[d]))) { valid = false; break; }
                        }
                        if (!valid) continue;
                        ++worker.bindings_by_depth[slot];
                        worker.embedding[slot] = v;
                        if (!homo) worker.used[v] = true;
                        bool proceed = subsets(slot + 1, homo ? i : i + 1);
                        if (!homo) worker.used[v] = false;
                        if (!proceed) return false;
                    }
                    return true;
                };
                bool proceed = subsets(depth,begin);
                worker.candidates.release(depth);
                return proceed;
            }
            for (uint32_t i = begin; i < end; ++i) {
                if (cancelled()) { worker.candidates.release(depth); return false; }
                if (threads > 1 && ((i - begin) % 64 == 0))
                    while (queue.donate(worker.embedding, depth, i, end, split_threshold, id)) {}
                Vertex v = view.values[i];
                if (!retained(v)) continue;
                ++worker.states;
                ++worker.states_by_depth[depth];
                if (!direct_domain && !view.exact && !worker.candidates.accepts(depth, v, worker.embedding)) continue;
                if (!direct_domain && !homo && (worker.used[v] || data_graph_->getVertexDegree(v) < query->getVertexDegree(u))) continue;
                if (!direct_domain && query->checkEdgeExistence(u, u) && !data_graph_->checkEdgeExistence(v, v)) continue;
                worker.embedding[depth] = v;
                if (!worker.equivalence.isCanonical(depth, worker.embedding)) continue;
                ++worker.bindings_by_depth[depth];
                if (!homo) worker.used[v] = true;
                bool supported = forward_check(depth);
                bool proceed = supported
                    ? search(depth + 1, 0, std::numeric_limits<uint32_t>::max())
                    : !cancelled();
                if (!homo) worker.used[v] = false;
                if (!proceed) { worker.candidates.release(depth); return false; }
            }
            worker.candidates.release(depth);
            return true;
        };
        try {
            SearchTask task;
            while (!cancelled()) {
                const auto waiting = std::chrono::steady_clock::now();
                bool acquired = queue.take(task, id);
                worker.queue_wait_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now() - waiting).count();
                if (!acquired) break;
                // A task guard must finish even if allocation or output throws.
                struct Finish {
                    SearchTaskQueue& queue;
                    ~Finish() { queue.finish(); }
                } finish{queue};
                ++worker.processed;
                worker.candidates.releaseAll();
                if (worker.pruner) worker.pruner->discardDomains();
                for (size_t i = 0; i < task.prefix.size(); ++i) {
                    worker.embedding[i + 1] = task.prefix[i];
                    if (!homo) worker.used[task.prefix[i]] = true;
                }
                bool complete = search(task.prefix.size() + 1, task.begin, task.end);
                for (Vertex v : task.prefix) if (!homo) worker.used[v] = false;
                if (complete) ++worker.completed;
            }
            // Even timeout cancellation drains rows already found into the result file.
            flush();
        } catch (...) { record_failure(); }
    };
    if (threads == 1) {
        try { run_worker(0); } catch (...) { record_failure(); }
    } else {
        std::vector<std::thread> pool;
        pool.reserve(threads);
        std::mutex start_mutex;
        std::condition_variable start_ready;
        bool started = false;
        try {
            for (uint32_t id = 0; id < threads; ++id) pool.emplace_back([&, id] {
                try {
                    {
                        std::unique_lock<std::mutex> lock(start_mutex);
                        start_ready.wait(lock, [&] { return started; });
                    }
                    run_worker(id);
                } catch (...) { record_failure(); }
            });
        } catch (...) { record_failure(); }
        {
            std::lock_guard<std::mutex> lock(start_mutex);
            started = true;
        }
        start_ready.notify_all();
        for (auto& thread : pool) thread.join();
    }
    if (failure) std::rethrow_exception(failure);
    emb_count_ = reserved.load();
    timed_out_ = reason.load() == StopReason::time;
    enumeration_time_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - enumeration_start).count();
    tasks_created_ = queue.created();
    tasks_split_ = queue.splits();
    peak_queued_tasks_ = queue.peak();
    stolen_tasks_ = queue.stolen();
    for (const auto& worker : workers) {
        active_workers_ += worker->processed != 0;
        tasks_processed_ += worker->processed;
        tasks_completed_ += worker->completed;
        result_batches_ += worker->batches;
        state_count_ += worker->states;
        intersection_count_ += worker->candidates.intersections;
        forward_domain_handoffs_ += worker->domain_handoffs;
        forward_domain_values_reused_ += worker->domain_values_reused;
        for (uint32_t d = 1; d <= n; ++d) {
            dfs_frames_by_depth_[d] += worker->frames_by_depth[d];
            dfs_states_by_depth_[d] += worker->states_by_depth[d];
            dfs_bindings_by_depth_[d] += worker->bindings_by_depth[d];
            dfs_computations_by_depth_[d] += worker->candidates.computations_by_depth[d];
            dfs_hits_by_depth_[d] += worker->candidates.cache_hits_by_depth[d];
            if (worker->pruner) {
                forward_computations_by_depth_[d] += worker->pruner->candidates.computations_by_depth[d];
                forward_hits_by_depth_[d] += worker->pruner->candidates.cache_hits_by_depth[d];
            }
        }
        dfs_candidate_computations_ += worker->candidates.computations;
        dfs_candidate_cache_hits_ += worker->candidates.cache_hits;
        candidate_computations_ += worker->candidates.computations;
        candidate_cache_hits_ += worker->candidates.cache_hits;
        candidate_shared_hits_ += worker->candidates.shared_hits;
        peak_candidate_buffer_bytes_ += worker->candidates.peak_buffer_bytes;
        candidate_scan_fallbacks_ += worker->candidates.scan_fallbacks;
        queue_wait_ns_ += worker->queue_wait_ns;
        if (worker->pruner) {
            const auto& stats = worker->pruner->stats;
            forward_checks_ += stats.checks;
            filter_pruned_ += stats.pruned;
            forward_pruned_ += stats.empty_domain_pruned;
            forward_candidate_visits_ += stats.visits;
#define ADD_PRUNING_STAT(field) pruning_stats_.field += stats.field
            ADD_PRUNING_STAT(failure_hits); ADD_PRUNING_STAT(failure_inserts); ADD_PRUNING_STAT(failure_resets);
            ADD_PRUNING_STAT(hall_checks); ADD_PRUNING_STAT(hall_pruned);
            ADD_PRUNING_STAT(arc_checks); ADD_PRUNING_STAT(arc_pruned); ADD_PRUNING_STAT(budget_skips);
            ADD_PRUNING_STAT(peak_domain_values); ADD_PRUNING_STAT(peak_failure_entries);
            ADD_PRUNING_STAT(peak_failure_bytes); ADD_PRUNING_STAT(failure_slots);
            ADD_PRUNING_STAT(failure_lookups); ADD_PRUNING_STAT(failure_misses); ADD_PRUNING_STAT(failure_auto_disabled);
            ADD_PRUNING_STAT(unaffected_domains_skipped); ADD_PRUNING_STAT(existence_early_exits);
            ADD_PRUNING_STAT(terminal_domains_materialized); ADD_PRUNING_STAT(terminal_buffer_peak_bytes);
            ADD_PRUNING_STAT(containment_skipped_prefixes); ADD_PRUNING_STAT(arc_skipped_prefixes);
            ADD_PRUNING_STAT(failure_bytes); ADD_PRUNING_STAT(empty_domain_pruned);
            ADD_PRUNING_STAT(arc_values_removed); ADD_PRUNING_STAT(containment_values_removed);
            ADD_PRUNING_STAT(containment_checks); ADD_PRUNING_STAT(containment_pruned);
#undef ADD_PRUNING_STAT
            const auto& lookahead = worker->pruner->candidates;
            candidate_scan_fallbacks_ += lookahead.scan_fallbacks;
            forward_intersections_ += lookahead.intersections;
            forward_cache_hits_ += lookahead.cache_hits;
            forward_candidate_computations_ += lookahead.computations;
            intersection_count_ += lookahead.intersections;
            candidate_computations_ += lookahead.computations;
            candidate_cache_hits_ += lookahead.cache_hits;
            candidate_shared_hits_ += lookahead.shared_hits;
            peak_candidate_buffer_bytes_ += lookahead.peak_buffer_bytes;
        }
        equivalence_pruned_prefixes_ += worker->equivalence.pruned_prefixes;
        equivalence_expanded_matches_ += worker->exported_expanded;
    }
}
