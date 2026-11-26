#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include "../configuration/config.h"

struct Parameters {
    std::string data, query, output;
    bool all_results = false;
    bool summary_only = true, star_count = true, clique_count = true;
    bool lazy_candidates = true, smallest_first = true, threads_explicit = false;
    bool forward_check = false;
    bool hall_check = false, arc_check = false, stealing = false, mmap_graph = false;
    bool scan_incoming = true;
    std::string storage = "auto";
    uint32_t workspace_mb = 32, heap_limit_mb = 0, csr_buffer_mb = 0, arc_max_depth = 3;
    bool containment_check = false, adaptive_failure = true;
    uint32_t failure_cache = 0, filter_budget = 8192;
    uint32_t threads = 1;
    uint32_t split_threshold = 256, result_buffer_rows = 256;
    bool successor_equivalence = SUCCESSOR_EQUIVALENT_SET == 1;
    std::optional<uint64_t> count_limit;
    std::optional<uint32_t> time_limit;
};

