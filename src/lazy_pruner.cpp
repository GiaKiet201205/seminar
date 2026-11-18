#include "lazy_pruner.h"
#include <numeric>
#include <unordered_map>
#include <unordered_set>

LazyPruner::LazyPruner(const Graph* query, Graph* data, const std::vector<Vertex>& order,
                     bool smallest_first, bool homo, LazyPruningOptions options)
    : query_(query), data_(data), order_(order), homo_(homo), options_(options),
      affected_(order.size()), domains_(order.size()),
      candidates(query, data, order, smallest_first, options.workspace_bytes / 2) {
    key_words_ = order.size() * 3 + 2;
    failure_slots_ = std::min<uint64_t>(options.failure_capacity,
        (options.workspace_bytes / 4) / (sizeof(Vertex) * key_words_ + sizeof(uint32_t)));
    failure_keys_.resize(failure_slots_ * key_words_);
    failure_lengths_.assign(failure_slots_, 0);
    stats.failure_bytes = failure_keys_.capacity() * sizeof(Vertex) + failure_lengths_.capacity() * sizeof(uint32_t);
    domain_limit_ = (options.workspace_bytes / 4) / (sizeof(Vertex) * 2);
    for (uint32_t depth = 1; depth < order.size(); ++depth)
        for (uint32_t next = depth + 1; next < order.size(); ++next) {
            Vertex u = order[depth], w = order[next];
            if (depth == 1 || query->checkEdgeExistence(u, w) || query->checkEdgeExistence(w, u) ||
                (!homo && query->getVertexLabel(u) == query->getVertexLabel(w)))
                affected_[depth].push_back(next);
        }
}

std::vector<Vertex> LazyPruner::failureKey(uint32_t target, uint32_t bound,
                                         const std::vector<Vertex>& mapping) const {
    // Target identity captures label, degree and self-loop constraints. Include
    // every bound arc dependency and every used vertex of the target label.
    // Unrelated prefix assignments cannot change this domain's feasibility.
    std::vector<Vertex> key{order_[target]};
    for (uint32_t d = 1; d <= bound; ++d) {
        uint32_t mask = (query_->checkEdgeExistence(order_[d], order_[target]) ? 1 : 0) |
                        (query_->checkEdgeExistence(order_[target], order_[d]) ? 2 : 0);
        if (mask) { key.push_back(d); key.push_back(mapping[d]); }
    }
    key.push_back(MAX_VERTEX_ID);
    if (!homo_) {
        std::vector<Vertex> excluded;
        for (uint32_t d = 1; d <= bound; ++d)
            if (query_->getVertexLabel(order_[d]) == query_->getVertexLabel(order_[target]))
                excluded.push_back(mapping[d]);
        std::sort(excluded.begin(), excluded.end());
        key.insert(key.end(), excluded.begin(), excluded.end());
    }
    return key;
}

void LazyPruner::remember(const std::vector<Vertex>& key) {
    if (!failure_slots_) return;
    size_t slot = failureSlot(key);
    if (failure_lengths_[slot]) ++stats.failure_resets;
    else ++failure_entries_;
    std::copy(key.begin(), key.end(), failure_keys_.begin() + slot * key_words_);
    failure_lengths_[slot] = key.size();
    ++stats.failure_inserts;
    stats.peak_failure_entries = std::max<uint64_t>(stats.peak_failure_entries, failure_entries_);
}

size_t LazyPruner::failureSlot(const std::vector<Vertex>& key) const {
    uint64_t hash = 1469598103934665603ULL;
    for (Vertex value : key) { hash ^= value; hash *= 1099511628211ULL; }
    return hash % failure_slots_;
}

bool LazyPruner::knownFailure(const std::vector<Vertex>& key) const {
    if (!failure_slots_) return false;
    size_t slot = failureSlot(key);
    return failure_lengths_[slot] == key.size() &&
           std::equal(key.begin(), key.end(), failure_keys_.begin() + slot * key_words_);
}

bool LazyPruner::check(uint32_t bound, const std::vector<Vertex>& mapping,
                       const std::vector<bool>& used, const std::function<bool()>& cancelled) {
    const bool strong = options_.hall || options_.arc;
    uint64_t values = 0, work = 0;
    auto valid = [&](uint32_t d, Vertex v) {
        Vertex u = order_[d];
        return (homo_ || (!used[v] && data_->getVertexDegree(v) >= query_->getVertexDegree(u))) &&
               (!query_->checkEdgeExistence(u, u) || data_->checkEdgeExistence(v, v));
    };
    const uint32_t n = order_.size() - 1;
    // Release capacities across all depths; speculative domains never survive
    // a call, and retaining differently sized old domains would exceed budget.
    for (auto& domain : domains_) std::vector<Vertex>().swap(domain);
    for (uint32_t d = bound + 1; d <= n; ++d) {
        if (!strong && !std::binary_search(affected_[bound].begin(), affected_[bound].end(), d)) continue;
        if (cancelled()) return false;
        ++stats.checks;
        std::vector<Vertex> key;
        if (options_.failure_capacity) {
            key = failureKey(d, bound, mapping);
            if (knownFailure(key)) { ++stats.failure_hits; ++stats.pruned; return false; }
        }
        auto view = candidates.prepare(d, mapping, bound);
        bool support = false, exceeded = false;
        for (uint32_t i = 0; i < view.count; ++i) {
            if (i % 256 == 0 && cancelled()) { candidates.release(d); return false; }
            if (strong && ++work > options_.budget) { exceeded = true; break; }
            ++stats.visits;
            Vertex v = view.values[i];
            if (!view.exact && !candidates.accepts(d, v, mapping, bound)) continue;
            if (!valid(d, v)) continue;
            support = true;
            if (!strong) break;
            if (values >= domain_limit_) { exceeded = true; break; }
            domains_[d].push_back(v);
            stats.peak_domain_values = std::max(stats.peak_domain_values, ++values);
        }
        candidates.release(d);
        if (exceeded) { ++stats.budget_skips; return true; }
        if (!support) {
            remember(key);
            ++stats.pruned;
            return false;
        }
    }
    if (!strong || bound == n) return true;
    // Enforce arc support among remaining roles, preserving both directions.
    // Each deletion is sound even if the fixed-point loop later hits its budget.
    if (options_.arc) {
        ++stats.arc_checks;
        bool changed;
        do {
            changed = false;
            for (uint32_t a = bound + 1; a <= n; ++a)
                for (uint32_t b = bound + 1; b <= n; ++b) {
                    if (a == b) continue;
                    bool ab = query_->checkEdgeExistence(order_[a], order_[b]);
                    bool ba = query_->checkEdgeExistence(order_[b], order_[a]);
                    if (!ab && !ba) continue;
                    auto& domain = domains_[a];
                    size_t keep = 0;
                    for (Vertex v : domain) {
                        bool support = false;
                        for (Vertex w : domains_[b]) {
                            if (++work > options_.budget) { ++stats.budget_skips; return true; }
                            if (work % 256 == 0 && cancelled()) return false;
                            if ((!homo_ && v == w) || (ab && !data_->checkEdgeExistence(v, w)) ||
                                (ba && !data_->checkEdgeExistence(w, v))) continue;
                            support = true; break;
                        }
                        if (support) domain[keep++] = v;
                    }
                    changed |= keep != domain.size();
                    domain.resize(keep);
                    if (domain.empty()) { ++stats.arc_pruned; ++stats.pruned; return false; }
                }
        } while (changed);
    }
    // Maximum bipartite matching is a necessary condition for injectivity:
    // every remaining role must have a distinct representative in its domain.
    if (options_.hall && !homo_) {
        ++stats.hall_checks;
        std::vector<uint32_t> roles(n - bound);
        std::iota(roles.begin(), roles.end(), bound + 1);
        std::stable_sort(roles.begin(), roles.end(), [&](uint32_t a, uint32_t b) {
            return domains_[a].size() < domains_[b].size();
        });
        std::unordered_map<Vertex, uint32_t> owner;
        std::unordered_set<Vertex> seen;
        bool exceeded = false;
        std::function<bool(uint32_t)> augment = [&](uint32_t role) {
            for (Vertex v : domains_[role]) {
                if (++work > options_.budget || (work % 256 == 0 && cancelled())) {
                    exceeded = true; return false;
                }
                if (!seen.insert(v).second) continue;
                auto found = owner.find(v);
                if (found == owner.end() || augment(found->second)) { owner[v] = role; return true; }
                if (exceeded) return false;
            }
            return false;
        };
        for (uint32_t role : roles) {
            seen.clear();
            if (!augment(role)) {
                if (cancelled()) return false;
                if (exceeded) { ++stats.budget_skips; return true; }
                ++stats.hall_pruned; ++stats.pruned; return false;
            }
        }
    }
    return !cancelled();
}
