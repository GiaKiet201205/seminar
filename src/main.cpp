#include <chrono>
#include <thread>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <getopt.h>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <unistd.h>
#include "../graph/graph.h"
#include "subgraph_enumeration.h"
#include "result_file.h"
#include "runtime_metrics.h"
#include "checked_count.h"

namespace fs = std::filesystem;

static uint64_t unsignedNumber(const char* text, uint64_t maximum) {
    std::string value(text);
    if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos)
        throw std::runtime_error("Expected a nonnegative integer: " + value);
    size_t consumed;
    uint64_t parsed = std::stoull(value, &consumed);
    if (consumed != value.size() || parsed > maximum) throw std::runtime_error("Number out of range: " + value);
    return parsed;
}

static void usage() {
    std::cout << "Usage: main.o DATA_FILE [--query QUERY_FILE] [--output RESULT.csv]\n"
              << "       main.o --data DATA_FILE [--query QUERY_FILE] [options]\n\n"
              << "Data: binary CSR (.tcsr), SNAP edge list (.txt/.txt.gz), or labeled .graph.\n"
              << "Default query: 0 -> 1 -> 2, all labels 0.\n"
              << "--all             Search all matches; rejects finite limits\n"
              << "--output-mode summary|matches  Summary CSV (default) or full mapping JSON\n"
              << "--num N|MAX       Optional match cap (default: disabled; MAX disables it)\n"
              << "--time-limit S|MAX Optional seconds cap (default: disabled; MAX disables it)\n"
              << "--threads N|auto             Lazy DFS workers (default 1)\n"
              << "--split-threshold N          Donate large candidate ranges (default 256)\n"
              << "--result-buffer-rows N       Rows per worker/output batch (default 256)\n"
              << "--clique-count auto|off       Exact reciprocal K3 count for unlimited summary (default auto)\n"
              << "--star-count auto|off         Exact star formula for unlimited summary (default auto)\n"
              << "--candidate-mode lazy|eager    On-demand CSR candidates (default lazy)\n"
              << "--intersection-order size|query  Operand ordering in lazy mode (default size)\n"
              << "--successor-equivalence on|off  Directed query compression (default on)\n"
              << "--forward-check on|off        Lazy forward checking (default off)\n"
              << "--hall-check on|off           Distinct-domain feasibility (default off)\n"
              << "--arc-check on|off            Unbound arc consistency (default off)\n"
              << "--containment-check on|off    Lazy neighbor-domain containment (default off)\n"
              << "--arc-max-depth N            Run AC through bound depth N (default 3)\n"
              << "--csr-buffer-mb N            Bounded mapped outgoing-row LRU (default 0)\n"
              << "--failure-cache N             Failed-domain entries/worker (default 0)\n"
              << "--failure-policy adaptive|fixed  Stop zero-hit cache after warmup (default adaptive)\n"
              << "--filter-budget N             Strong-filter work budget/prefix (default 8192)\n"
              << "--scheduler shared|steal      Lazy task scheduler (default shared)\n"
              << "--graph-storage auto|memory|mmap  Auto maps binary CSR in lazy mode (default auto)\n"
              << "--incoming-mode scan|memory  Avoid incoming CSR or build it (default scan)\n"
              << "--workspace-mb N            Total lazy candidate/filter array budget (default 32; 0 scans)\n"
              << "--heap-limit-mb N           Linux heap/anonymous allocation limit (default 0: inherited)\n"
              << "--output PATH     One result file (default results/<data>_<unique-run>.csv)\n";
}

static Parameters parseArgs(int argc, char** argv) {
    Parameters parameters;
    static const option options[] = {
        {"data", required_argument, nullptr, 'd'},
        {"query", required_argument, nullptr, 'q'},
        {"output", required_argument, nullptr, 'o'},
        {"all", no_argument, nullptr, 'a'},
        {"output-mode", required_argument, nullptr, 'f'},
        {"num", required_argument, nullptr, 'n'},
        {"time-limit", required_argument, nullptr, 't'},
        {"successor-equivalence", required_argument, nullptr, 'e'},
        {"forward-check", required_argument, nullptr, 'F'},
        {"hall-check", required_argument, nullptr, 1001},
        {"arc-check", required_argument, nullptr, 1002},
        {"failure-cache", required_argument, nullptr, 1003},
        {"filter-budget", required_argument, nullptr, 1004},
        {"scheduler", required_argument, nullptr, 1005},
        {"graph-storage", required_argument, nullptr, 1006},
        {"incoming-mode", required_argument, nullptr, 1007},
        {"workspace-mb", required_argument, nullptr, 1008},
        {"heap-limit-mb", required_argument, nullptr, 1009},
        {"csr-buffer-mb", required_argument, nullptr, 1010},
        {"arc-max-depth", required_argument, nullptr, 1011},
        {"containment-check", required_argument, nullptr, 1012},
        {"failure-policy", required_argument, nullptr, 1013},
        {"star-count", required_argument, nullptr, 1014},
        {"clique-count", required_argument, nullptr, 1015},
        {"candidate-mode", required_argument, nullptr, 'm'},
        {"intersection-order", required_argument, nullptr, 'i'},
        {"threads", required_argument, nullptr, 'j'},
        {"split-threshold", required_argument, nullptr, 's'},
        {"result-buffer-rows", required_argument, nullptr, 'b'},
        {"help", no_argument, nullptr, 'h'},
        {nullptr, 0, nullptr, 0}
    };
    int selected;
    while ((selected = getopt_long(argc, argv, "d:q:o:n:t:h", options, nullptr)) != -1) {
        switch (selected) {
            case 'd': parameters.data = optarg; break;
            case 'q': parameters.query = optarg; break;
            case 'o': parameters.output = optarg; break;
            case 'a': parameters.all_results = true; break;
            case 'f':
                if (std::string(optarg) != "summary" && std::string(optarg) != "matches")
                    throw std::runtime_error("--output-mode must be summary or matches");
                parameters.summary_only = std::string(optarg) == "summary";
                break;
            case 'n':
                if (std::string(optarg) == "MAX") parameters.count_limit.reset();
                else parameters.count_limit = unsignedNumber(optarg, std::numeric_limits<uint64_t>::max());
                break;
            case 't':
                if (std::string(optarg) == "MAX") parameters.time_limit.reset();
                else parameters.time_limit = unsignedNumber(optarg, std::numeric_limits<uint32_t>::max());
                break;
            case 'e':
                if (std::string(optarg) != "on" && std::string(optarg) != "off")
                    throw std::runtime_error("--successor-equivalence must be on or off");
                parameters.successor_equivalence = std::string(optarg) == "on";
                break;
            case 'F':
                if (std::string(optarg) != "on" && std::string(optarg) != "off")
                    throw std::runtime_error("--forward-check must be on or off");
                parameters.forward_check = std::string(optarg) == "on";
                break;
            case 1001:
            case 1002:
                if (std::string(optarg) != "on" && std::string(optarg) != "off")
                    throw std::runtime_error("Filter switches must be on or off");
                (selected == 1001 ? parameters.hall_check : parameters.arc_check) = std::string(optarg) == "on";
                break;
            case 1003:
                parameters.failure_cache = unsignedNumber(optarg, std::numeric_limits<uint32_t>::max());
                break;
            case 1004:
                parameters.filter_budget = unsignedNumber(optarg, std::numeric_limits<uint32_t>::max());
                if (!parameters.filter_budget) throw std::runtime_error("Filter budget must be positive");
                break;
            case 1005:
                if (std::string(optarg) != "shared" && std::string(optarg) != "steal")
                    throw std::runtime_error("--scheduler must be shared or steal");
                parameters.stealing = std::string(optarg) == "steal";
                break;
            case 1006:
                if (std::string(optarg) != "auto" && std::string(optarg) != "memory" && std::string(optarg) != "mmap")
                    throw std::runtime_error("--graph-storage must be auto, memory or mmap");
                parameters.storage = optarg;
                parameters.mmap_graph = std::string(optarg) == "mmap";
                break;
            case 1007:
                if (std::string(optarg) != "scan" && std::string(optarg) != "memory")
                    throw std::runtime_error("--incoming-mode must be scan or memory");
                parameters.scan_incoming = std::string(optarg) == "scan";
                break;
            case 1008:
                parameters.workspace_mb = unsignedNumber(optarg, std::numeric_limits<uint32_t>::max());
                break;
            case 1015:
                if (std::string(optarg) != "auto" && std::string(optarg) != "off")
                    throw std::runtime_error("--clique-count must be auto or off");
                parameters.clique_count = std::string(optarg) == "auto";
                break;
            case 1014:
                if (std::string(optarg) != "auto" && std::string(optarg) != "off")
                    throw std::runtime_error("--star-count must be auto or off");
                parameters.star_count = std::string(optarg) == "auto";
                break;
            case 1013:
                if (std::string(optarg) != "adaptive" && std::string(optarg) != "fixed")
                    throw std::runtime_error("--failure-policy must be adaptive or fixed");
                parameters.adaptive_failure = std::string(optarg) == "adaptive";
                break;
            case 1010:
                parameters.csr_buffer_mb = unsignedNumber(optarg, std::numeric_limits<uint32_t>::max());
                break;
            case 1011:
                parameters.arc_max_depth = unsignedNumber(optarg, std::numeric_limits<uint32_t>::max());
                break;
            case 1012:
                if (std::string(optarg) != "on" && std::string(optarg) != "off")
                    throw std::runtime_error("--containment-check must be on or off");
                parameters.containment_check = std::string(optarg) == "on";
                break;
            case 1009:
                parameters.heap_limit_mb = unsignedNumber(optarg, std::numeric_limits<uint32_t>::max());
                break;
            case 'm':
                if (std::string(optarg) != "lazy" && std::string(optarg) != "eager")
                    throw std::runtime_error("--candidate-mode must be lazy or eager");
                parameters.lazy_candidates = std::string(optarg) == "lazy";
                break;
            case 'i':
                if (std::string(optarg) != "size" && std::string(optarg) != "query")
                    throw std::runtime_error("--intersection-order must be size or query");
                parameters.smallest_first = std::string(optarg) == "size";
                break;
            case 'j':
                parameters.threads_explicit = true;
                parameters.threads = std::string(optarg) == "auto" ? std::max(1u, std::thread::hardware_concurrency())
                    : unsignedNumber(optarg, std::numeric_limits<uint32_t>::max());
                if (!parameters.threads) throw std::runtime_error("--threads must be positive or auto");
                break;
            case 's':
                parameters.split_threshold = unsignedNumber(optarg, std::numeric_limits<uint32_t>::max());
                if (parameters.split_threshold < 2) throw std::runtime_error("--split-threshold must be at least 2");
                break;
            case 'b':
                parameters.result_buffer_rows = unsignedNumber(optarg, std::numeric_limits<uint32_t>::max());
                if (!parameters.result_buffer_rows) throw std::runtime_error("--result-buffer-rows must be positive");
                break;
            case 'h': usage(); std::exit(0);
            default: throw std::runtime_error("Invalid command-line option; use --help");
        }
    }
    if (optind < argc && parameters.data.empty()) parameters.data = argv[optind++];
    if (optind != argc || parameters.data.empty()) throw std::runtime_error("Provide one data file; use --help");
    if (parameters.all_results && (parameters.count_limit || parameters.time_limit))
        throw std::runtime_error("--all requires unlimited results and time; remove --num and --time-limit or set them to MAX");
    if (!parameters.lazy_candidates && parameters.threads_explicit && parameters.threads > 1)
        throw std::runtime_error("Multiple workers require --candidate-mode lazy; eager supports --threads 1");
    if (!parameters.lazy_candidates && parameters.forward_check)
        throw std::runtime_error("--forward-check on requires --candidate-mode lazy");
    if (!parameters.lazy_candidates && (parameters.hall_check || parameters.arc_check ||
            parameters.failure_cache || parameters.containment_check || parameters.csr_buffer_mb ||
            parameters.stealing || parameters.mmap_graph))
        throw std::runtime_error("Lazy filters, work stealing and mmap require --candidate-mode lazy");
    return parameters;
}

static fs::path defaultOutput(const std::string& data, bool summary_only) {
    std::string name = fs::path(data).filename().string();
    for (char& c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_' && c != '.') c = '_';
    }
    auto run = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return fs::path("results") / (name + "_" + std::to_string(run) + "_" + std::to_string(getpid()) +
                                  (summary_only ? ".csv" : ".json"));
}

int main(int argc, char** argv) {
    std::string error_path;
    bool result_published = false;
    try {
        Parameters parameters = parseArgs(argc, argv);
        const fs::path output = parameters.output.empty() ? defaultOutput(parameters.data, parameters.summary_only) : fs::path(parameters.output);
        if (fs::exists(output) || fs::exists(output.string() + ".part"))
            throw std::runtime_error("Result file already exists: " + output.string());
        if (!output.parent_path().empty()) fs::create_directories(output.parent_path());
        error_path = output.string() + ".error.json";
        applyHeapLimit(parameters.heap_limit_mb);
        const auto start = std::chrono::steady_clock::now();
        std::cout << "Result limit: " << (parameters.count_limit ? std::to_string(*parameters.count_limit) : "disabled") << '\n'
                  << "Time limit: " << (parameters.time_limit ? std::to_string(*parameters.time_limit) + " seconds" : "disabled") << '\n';
        std::cout << "Successor equivalence: " << (parameters.successor_equivalence ? "enabled" : "disabled") << '\n';
        std::cout << "Loading Graphs" << std::endl;
        std::cout << "Candidate mode: " << (parameters.lazy_candidates ? "lazy CSR" : "eager relations/tries") << '\n';
        Graph data(HOMOMORPHISM == 0 && !parameters.lazy_candidates, !parameters.lazy_candidates),
              query(HOMOMORPHISM == 0 && !parameters.lazy_candidates, false);
        if (parameters.storage == "auto" && parameters.lazy_candidates) {
            std::ifstream probe(parameters.data, std::ios::binary);
            char magic[8]{};
            probe.read(magic, sizeof(magic));
            parameters.mmap_graph = std::string(magic, sizeof(magic)) == "TRIFCSR1";
        }
        parameters.scan_incoming = parameters.lazy_candidates && parameters.scan_incoming;
        data.useIncomingScan(parameters.scan_incoming);
        if (parameters.mmap_graph) data.loadBinaryCSR(parameters.data, true);
        else data.loadGraphFromFile(parameters.data);
        data.setCSRBufferBytes(uint64_t(parameters.csr_buffer_mb) * 1024 * 1024);
        if (parameters.query.empty()) query.loadDefaultQuery();
        else query.loadGraphFromFile(parameters.query);
        if (query.getVerticesCount() >= MAX_QUERY_SIZE)
            throw std::runtime_error("Query must contain fewer than " + std::to_string(MAX_QUERY_SIZE) + " vertices");
        query.buildCoreTable();
        const double loading = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        data.printGraphMetaData();
        std::cout << "Query: " << (parameters.query.empty() ? "builtin path 0 -> 1 -> 2" : parameters.query) << '\n';
        std::cout << "Graph Loading Time (s):" << loading << '\n';
        ResultFile result(output, parameters, data, query);
        SubgraphEnum enumeration(&data);
        enumeration.enable_star_count = parameters.star_count;
        enumeration.enable_clique_count = parameters.clique_count;
        enumeration.worker_threads = parameters.lazy_candidates ? parameters.threads : 1;
        enumeration.candidate_workspace_bytes = uint64_t(parameters.workspace_mb) * 1024 * 1024;
        enumeration.split_threshold = parameters.split_threshold;
        enumeration.result_buffer_rows = parameters.result_buffer_rows;
        if (!parameters.summary_only) {
            enumeration.on_match_batch = [&](const Vertex* rows, size_t count, size_t width) {
                result.appendBatch(rows, count, width);
            };
            enumeration.on_match = [&](const std::vector<Vertex>& mapping) { result.append(mapping); };
        }
        enumeration.use_lazy_candidates = parameters.lazy_candidates;
        enumeration.smallest_intersection_first = parameters.smallest_first;
        enumeration.enable_forward_check = parameters.forward_check;
        enumeration.enable_hall_check = parameters.hall_check;
        enumeration.enable_arc_check = parameters.arc_check;
        enumeration.arc_max_depth = parameters.arc_max_depth;
        enumeration.enable_containment_check = parameters.containment_check;
        enumeration.failure_cache_capacity = parameters.failure_cache;
        enumeration.adaptive_failure = parameters.adaptive_failure;
        enumeration.filter_budget = parameters.filter_budget;
        enumeration.work_stealing = parameters.stealing;
        enumeration.enable_successor_equivalence = parameters.successor_equivalence;
        std::cout << "Output mode: " << (parameters.summary_only ? "summary CSV (no mappings)" : "full mapping JSON") << '\n';
        std::cout << "Start Querying" << std::endl;
        enumeration.match(&query, "nd", parameters.count_limit, parameters.time_limit);
        const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        result.finish(enumeration, parameters, loading, wall);
        const double wall_finished = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        result.publish(wall_finished);
        result_published = true;
        std::cout << "========== RESULT INFO ============\n"
                  << "Results #:" << enumeration.emb_count_ << '\n'
                  << "Total Query Time (s):\t" << enumeration.query_time_ << '\n'
                  << "Wall Time including finish (s):\t" << wall_finished << '\n'
                  << "Enumeration Time (s):\t" << enumeration.enumeration_time_ << '\n'
                  << "Preprocessing Time (s):\t" << enumeration.preprocessing_time_ << '\n'
                  << "Ordering Time (s):\t" << enumeration.ordering_time_ << '\n'
                  << "Counting strategy: " << enumeration.counting_strategy_ << '\n'
                  << "State Count:\t" << enumeration.state_count_ << '\n'
                  << "Workers used: " << enumeration.active_workers_ << "/" << enumeration.worker_threads_used_ << '\n'
                  << "Tasks processed/split: " << enumeration.tasks_processed_ << "/" << enumeration.tasks_split_ << '\n'
                  << "Result batches: " << enumeration.result_batches_ << '\n'
                  << "Peak RSS (MiB): " << peakRssBytes() / (1024.0 * 1024.0) << '\n'
                  << "Lazy candidate cache hits: " << enumeration.candidate_cache_hits_ << '\n'
                  << "Peak lazy candidate buffers (KiB): " << enumeration.peak_candidate_buffer_bytes_ / 1024.0 << '\n'
                  << "Successor equivalence groups: " << enumeration.equivalence_groups_ << '\n'
                  << "Equivalent prefixes skipped: " << enumeration.equivalence_pruned_prefixes_ << '\n'
                  << "Mappings reconstructed: " << enumeration.equivalence_expanded_matches_ << '\n'
                  << "Status: " << resultStatus(enumeration, parameters) << '\n'
                  << "Result file: " << fs::absolute(output).string() << std::endl;
        return 0;
    } catch (const std::bad_alloc&) {
        reportFailure(error_path.c_str(), "out_of_memory", "allocation failed or heap limit reached", result_published);
        return 1;
    } catch (const MatchCountOverflow& error) {
        reportFailure(error_path.c_str(), "count_overflow", error.what(), result_published);
        return 1;
    } catch (const std::exception& error) {
        reportFailure(error_path.c_str(), "error", error.what(), result_published);
        return 1;
    }
}
