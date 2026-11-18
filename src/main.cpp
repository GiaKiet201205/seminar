#include <chrono>
#include <charconv>
#include <mutex>
#include <thread>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <getopt.h>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <unistd.h>
#include <sys/resource.h>
#include "../graph/graph.h"
#include "subgraph_enumeration.h"

namespace fs = std::filesystem;

struct Parameters {
    std::string data, query, output;
    bool all_results = false;
    bool summary_only = true;
    bool lazy_candidates = true, smallest_first = true, threads_explicit = false;
    bool forward_check = false;
    bool hall_check = false, arc_check = false, stealing = false, mmap_graph = false;
    bool scan_incoming = true;
    std::string storage = "auto";
    uint32_t workspace_mb = 32, heap_limit_mb = 0;
    uint32_t failure_cache = 0, filter_budget = 8192;
    uint32_t threads = 1;
    uint32_t split_threshold = 256, result_buffer_rows = 256;
    bool successor_equivalence = SUCCESSOR_EQUIVALENT_SET == 1;
    std::optional<uint64_t> count_limit;
    std::optional<uint32_t> time_limit;
};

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
              << "--candidate-mode lazy|eager    On-demand CSR candidates (default lazy)\n"
              << "--intersection-order size|query  Operand ordering in lazy mode (default size)\n"
              << "--successor-equivalence on|off  Directed query compression (default on)\n"
              << "--forward-check on|off        Lazy forward checking (default off)\n"
              << "--hall-check on|off           Distinct-domain feasibility (default off)\n"
              << "--arc-check on|off            Unbound arc consistency (default off)\n"
              << "--failure-cache N             Failed-domain entries/worker (default 0)\n"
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
            parameters.failure_cache || parameters.stealing || parameters.mmap_graph))
        throw std::runtime_error("Lazy filters, work stealing and mmap require --candidate-mode lazy");
    return parameters;
}

static uint64_t heapLimitBytes() {
    rlimit limit;
    if (getrlimit(RLIMIT_DATA, &limit)) throw std::runtime_error("Cannot inspect allocation limit");
    return limit.rlim_cur == RLIM_INFINITY ? 0 : limit.rlim_cur;
}

static void applyHeapLimit(uint32_t megabytes) {
    if (!megabytes) return;
    rlimit limit;
    if (getrlimit(RLIMIT_DATA, &limit)) throw std::runtime_error("Cannot inspect allocation limit");
    rlim_t requested = uint64_t(megabytes) * 1024 * 1024;
    if (limit.rlim_cur != RLIM_INFINITY) requested = std::min(requested, limit.rlim_cur);
    if (limit.rlim_max != RLIM_INFINITY) requested = std::min(requested, limit.rlim_max);
    limit.rlim_cur = requested;
    if (setrlimit(RLIMIT_DATA, &limit)) throw std::runtime_error("Cannot apply heap allocation limit");
}

static std::string jsonString(const std::string& value) {
    std::ostringstream out;
    out << '"';
    for (unsigned char character : value) {
        switch (character) {
            case '"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            default:
                if (character < 32) out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << unsigned(character) << std::dec;
                else out << character;
        }
    }
    out << '"';
    return out.str();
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

static std::string csvString(const std::string& value) {
    std::string escaped = "\"";
    for (char c : value) {
        if (c == '"') escaped += '"';
        escaped += c;
    }
    return escaped + '"';
}

static uint64_t peakRssBytes() {
    struct rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) return 0;
    return uint64_t(usage.ru_maxrss) * 1024; // Linux reports ru_maxrss in KiB.
}

// Stream optional mappings; summary mode writes only one CSV row at completion.
class ResultFile {
    fs::path path_, partial_;
    std::vector<char> buffer_ = std::vector<char>(1024 * 1024);
    std::ofstream out_;
    uint64_t rows_ = 0;
    std::mutex write_mutex_;
    std::streampos wall_position_;
    const Graph& data_;
    const Graph& query_;
public:
    ResultFile(const fs::path& path, const Parameters& parameters, const Graph& data, const Graph& query)
        : path_(path), partial_(path.string() + ".part"), data_(data), query_(query) {
        if (fs::exists(path_) || fs::exists(partial_)) throw std::runtime_error("Result file already exists: " + path_.string());
        if (!path_.parent_path().empty()) fs::create_directories(path_.parent_path());
        out_.rdbuf()->pubsetbuf(buffer_.data(), buffer_.size());
        out_.exceptions(std::ios::badbit | std::ios::failbit);
        out_.open(partial_, std::ios::binary);
        if (parameters.summary_only) return;
        out_ << std::setprecision(9)
             << "{\n  \"schema_version\": 1,\n  \"data_file\": " << jsonString(fs::absolute(parameters.data).string())
             << ",\n  \"query_file\": " << jsonString(parameters.query.empty() ? "builtin:path3" : fs::absolute(parameters.query).string())
             << ",\n  \"input_format\": " << jsonString(data.getInputFormat())
             << ",\n  \"directed\": true,\n  \"matching\": \"injective_non_induced\","
             << "\n  \"data_vertices\": " << data.getVerticesCount()
             << ",\n  \"data_arcs\": " << data.getEdgesCount()
             << ",\n  \"query_vertices\": " << query.getVerticesCount()
             << ",\n  \"query_arcs\": " << query.getEdgesCount()
             << ",\n  \"candidate_mode\": " << jsonString(parameters.lazy_candidates ? "lazy" : "eager")
             << ",\n  \"forward_check_enabled\": " << (parameters.forward_check ? "true" : "false")
             << ",\n  \"hall_check_enabled\": " << (parameters.hall_check ? "true" : "false")
             << ",\n  \"arc_check_enabled\": " << (parameters.arc_check ? "true" : "false")
             << ",\n  \"failure_cache_capacity\": " << parameters.failure_cache
             << ",\n  \"filter_budget\": " << parameters.filter_budget
             << ",\n  \"scheduler\": " << jsonString(parameters.stealing ? "steal" : "shared")
             << ",\n  \"graph_storage\": " << jsonString(parameters.mmap_graph ? "mmap" : "memory")
             << ",\n  \"incoming_mode\": " << jsonString(parameters.scan_incoming ? "scan" : "memory")
             << ",\n  \"workspace_bytes\": " << uint64_t(parameters.workspace_mb) * 1024 * 1024
             << ",\n  \"heap_limit_bytes\": " << heapLimitBytes()
             << ",\n  \"intersection_order\": " << jsonString(parameters.lazy_candidates ? (parameters.smallest_first ? "size" : "query") : "eager_native")
             << ",\n  \"edge_index_in_memory\": " << (data.hasEdgeIndex() ? "true" : "false")
             << ",\n  \"requested_threads\": " << parameters.threads
             << ",\n  \"configured_threads\": " << (parameters.lazy_candidates ? parameters.threads : 1)
             << ",\n  \"split_threshold\": " << parameters.split_threshold
             << ",\n  \"result_buffer_rows\": " << parameters.result_buffer_rows
             << ",\n  \"successor_equivalence_enabled\": " << (parameters.successor_equivalence ? "true" : "false")
             << ",\n  \"count_limit\": " << (parameters.count_limit ? std::to_string(*parameters.count_limit) : "null")
             << ",\n  \"time_limit_seconds\": " << (parameters.time_limit ? std::to_string(*parameters.time_limit) : "null")
             << ",\n  \"time_limit_scope\": \"enumeration_including_result_writes\","
             << "\n  \"query_vertex_ids\": [";
        for (Vertex u = 0; u < query.getVerticesCount(); ++u) {
            if (u) out_ << ',';
            out_ << query.getOriginalVertexId(u);
        }
        out_ << "],\n  \"matches\": [";
    }
    ~ResultFile() {
        if (out_.is_open()) {
            try { out_.close(); } catch (...) {}
        }
        std::error_code ignored;
        fs::remove(partial_, ignored);
    }
    void append(const std::vector<Vertex>& mapping) {
        appendBatch(mapping.data(), 1, mapping.size());
    }
    void appendBatch(const Vertex* rows, size_t count, size_t width) {
        if (!count) return;
        // Formatting and original-ID conversion happen in the worker, outside the write lock.
        std::string chunk;
        chunk.reserve(count * (width * 12 + 8));
        for (size_t row = 0; row < count; ++row) {
            chunk += row ? ",\n    [" : "\n    [";
            for (size_t u = 0; u < width; ++u) {
                if (u) chunk += ',';
                char digits[32];
                auto encoded = std::to_chars(digits, digits + sizeof(digits),
                                            data_.getOriginalVertexId(rows[row * width + u]));
                chunk.append(digits, encoded.ptr);
            }
            chunk += ']';
        }
        std::lock_guard<std::mutex> lock(write_mutex_);
        if (rows_) out_ << ',';
        out_.write(chunk.data(), chunk.size());
        rows_ += count;
    }
    void finish(const SubgraphEnum& enumeration, const Parameters& parameters, double loading, double wall) {
        if (!parameters.summary_only && rows_ != enumeration.emb_count_)
            throw std::runtime_error("Exported mapping count mismatch");
        const char* status = enumeration.timed_out_ ? "time_limit_reached" :
            (parameters.count_limit && enumeration.emb_count_ >= *parameters.count_limit ? "count_limit_reached" : "completed");
        if (parameters.summary_only) {
            out_ << "Thông số,Giá trị,Đơn vị\n";
            auto row = [&](const char* label, const auto& value, const char* unit = "") {
                std::ostringstream formatted;
                formatted << std::setprecision(9) << value;
                out_ << csvString(label) << ',' << csvString(formatted.str()) << ',' << csvString(unit) << '\n';
            };
            row("Dữ liệu", fs::absolute(parameters.data).string());
            row("Mẫu truy vấn", parameters.query.empty() ? "builtin:path3" : fs::absolute(parameters.query).string());
            row("Số đỉnh dữ liệu", data_.getVerticesCount(), "đỉnh");
            row("Số cạnh có hướng dữ liệu", data_.getEdgesCount(), "cạnh");
            row("Số đỉnh truy vấn", query_.getVerticesCount(), "đỉnh");
            row("Số cạnh truy vấn", query_.getEdgesCount(), "cạnh");
            row("Chế độ ứng viên", parameters.lazy_candidates ? "lazy" : "eager");
            row("Forward checking", parameters.forward_check ? "on" : "off");
            row("Hall checking", parameters.hall_check ? "on" : "off");
            row("Arc checking", parameters.arc_check ? "on" : "off");
            row("Dung lượng failure cache", parameters.failure_cache, "mục/worker");
            row("Ngân sách filter", parameters.filter_budget, "bước/prefix");
            row("Scheduler", parameters.stealing ? "steal" : "shared");
            row("Lưu trữ graph", parameters.mmap_graph ? "mmap" : "memory");
            row("Chế độ incoming", parameters.scan_incoming ? "scan" : "memory");
            row("Ngân sách mảng làm việc", uint64_t(parameters.workspace_mb) * 1024 * 1024, "byte");
            row("Giới hạn heap thực tế", heapLimitBytes(), "byte");
            row("Ước lượng mảng graph trong RAM", data_.residentGraphBytes(), "byte");
            row("Dung lượng incoming CSR", data_.incomingIndexBytes(), "byte");
            row("Số lần chuyển sang scan ứng viên", enumeration.candidate_scan_fallbacks_, "lần");
            row("Bộ nhớ failure cache", enumeration.pruning_stats_.failure_bytes, "byte");
            row("Số luồng", parameters.lazy_candidates ? enumeration.worker_threads_used_ : 1, "luồng");
            row("Giới hạn kết quả", parameters.count_limit ? std::to_string(*parameters.count_limit) : "Không giới hạn", "ánh xạ");
            row("Giới hạn thời gian", parameters.time_limit ? std::to_string(*parameters.time_limit) : "Không giới hạn", "giây");
            row("Trạng thái", status);
            row("Đã tìm hết", std::string(status) == "completed" ? "true" : "false");
            row("Tổng số ánh xạ", enumeration.emb_count_, "ánh xạ");
            row("Chế độ xuất kết quả", "summary (chỉ thống kê)");
            row("Số ánh xạ ghi ra đĩa", 0, "ánh xạ");
            row("Phạm vi thời gian truy vấn", "Chuẩn bị query và liệt kê/đếm; không gồm nạp graph hay ghi CSV cuối");
            row("Số trạng thái DFS (states)", enumeration.state_count_, "trạng thái");
            row("Số phép giao ứng viên", enumeration.intersection_count_, "phép giao");
            row("Số lần tái sử dụng ứng viên", enumeration.candidate_cache_hits_, "lần");
            row("Bộ đệm ứng viên cao nhất", enumeration.peak_candidate_buffer_bytes_, "byte");
            row("Số kiểm tra forward", enumeration.forward_checks_, "lần");
            row("Số prefix bị forward loại", enumeration.forward_pruned_, "prefix");
            row("Số ứng viên xét khi forward", enumeration.forward_candidate_visits_, "ứng viên");
            row("Số phép giao forward", enumeration.forward_intersections_, "phép giao");
            row("Số cache hit forward", enumeration.forward_cache_hits_, "lần");
            row("Số failure cache hit", enumeration.pruning_stats_.failure_hits, "lần");
            row("Số mục failure đã lưu", enumeration.pruning_stats_.failure_inserts, "mục");
            row("Số lần xóa failure cache", enumeration.pruning_stats_.failure_resets, "lần");
            row("Failure cache cao nhất", enumeration.pruning_stats_.peak_failure_entries, "mục");
            row("Số kiểm tra Hall", enumeration.pruning_stats_.hall_checks, "lần");
            row("Số prefix bị Hall loại", enumeration.pruning_stats_.hall_pruned, "prefix");
            row("Số kiểm tra arc", enumeration.pruning_stats_.arc_checks, "lần");
            row("Số prefix bị arc loại", enumeration.pruning_stats_.arc_pruned, "prefix");
            row("Số lần hết ngân sách filter", enumeration.pruning_stats_.budget_skips, "lần");
            row("Số giá trị domain cao nhất", enumeration.pruning_stats_.peak_domain_values, "giá trị");
            row("Số task lấy từ worker khác", enumeration.stolen_tasks_, "task");
            row("Thời gian chờ hàng đợi cộng dồn", enumeration.queue_wait_ns_, "ns");
            row("Tỷ lệ states/matches", enumeration.emb_count_
                ? double(enumeration.state_count_) / enumeration.emb_count_ : 0.0);
            row("Thời gian nạp dữ liệu", loading, "giây");
            row("Thời gian truy vấn", enumeration.query_time_, "giây");
            row("Thời gian liệt kê", enumeration.enumeration_time_, "giây");
            row("Thời gian trước khi hoàn tất file", wall, "giây");
            row("Phạm vi wall_seconds", "Đến sau finish: đóng và công bố file; chưa gồm cập nhật ô thời gian, fsync hoặc hủy graph");
            out_ << csvString("Tổng thời gian chạy") << ",\"";
            wall_position_ = out_.tellp();
            out_ << std::setw(32) << "" << "\",\"giây\"\n";
            row("RAM cao nhất", peakRssBytes(), "byte");
        } else {
            out_ << "\n  ],\n  \"summary\": {\n    \"status\": " << jsonString(status)
                 << ",\n    \"complete\": " << (std::string(status) == "completed" ? "true" : "false")
                 << ",\n    \"match_count\": " << rows_
                 << ",\n    \"loading_seconds\": " << loading
                 << ",\n    \"query_seconds\": " << enumeration.query_time_
                 << ",\n    \"enumeration_seconds\": " << enumeration.enumeration_time_
                 << ",\n    \"preprocessing_seconds\": " << enumeration.preprocessing_time_
                 << ",\n    \"ordering_seconds\": " << enumeration.ordering_time_
                 << ",\n    \"wall_before_finish_seconds\": " << wall
                 << ",\n    \"wall_seconds_scope\": \"through_finish_close_and_publish_excluding_timing_patch_fsync_and_graph_destruction\""
                 << ",\n    \"wall_seconds\": ";
            wall_position_ = out_.tellp();
            out_ << std::setw(32) << "null"
                 << ",\n    \"peak_rss_bytes\": " << peakRssBytes()
                 << ",\n    \"worker_threads\": " << enumeration.worker_threads_used_
                 << ",\n    \"active_workers\": " << enumeration.active_workers_
                 << ",\n    \"tasks_created\": " << enumeration.tasks_created_
                 << ",\n    \"tasks_processed\": " << enumeration.tasks_processed_
                 << ",\n    \"tasks_completed\": " << enumeration.tasks_completed_
                 << ",\n    \"tasks_split\": " << enumeration.tasks_split_
                 << ",\n    \"peak_queued_tasks\": " << enumeration.peak_queued_tasks_
                 << ",\n    \"result_batches\": " << enumeration.result_batches_
                 << ",\n    \"candidate_computations\": " << (parameters.lazy_candidates ? std::to_string(enumeration.candidate_computations_) : "null")
                 << ",\n    \"forward_checks\": " << enumeration.forward_checks_
                 << ",\n    \"forward_pruned_prefixes\": " << enumeration.forward_pruned_
                 << ",\n    \"forward_candidate_visits\": " << enumeration.forward_candidate_visits_
                 << ",\n    \"forward_intersections\": " << enumeration.forward_intersections_
                 << ",\n    \"forward_cache_hits\": " << enumeration.forward_cache_hits_
                 << ",\n    \"failure_cache_hits\": " << enumeration.pruning_stats_.failure_hits
                 << ",\n    \"failure_cache_inserts\": " << enumeration.pruning_stats_.failure_inserts
                 << ",\n    \"failure_cache_resets\": " << enumeration.pruning_stats_.failure_resets
                 << ",\n    \"peak_failure_entries\": " << enumeration.pruning_stats_.peak_failure_entries
                 << ",\n    \"hall_checks\": " << enumeration.pruning_stats_.hall_checks
                 << ",\n    \"hall_pruned_prefixes\": " << enumeration.pruning_stats_.hall_pruned
                 << ",\n    \"arc_checks\": " << enumeration.pruning_stats_.arc_checks
                 << ",\n    \"arc_pruned_prefixes\": " << enumeration.pruning_stats_.arc_pruned
                 << ",\n    \"filter_budget_skips\": " << enumeration.pruning_stats_.budget_skips
                 << ",\n    \"peak_domain_values\": " << enumeration.pruning_stats_.peak_domain_values
                 << ",\n    \"stolen_tasks\": " << enumeration.stolen_tasks_
                 << ",\n    \"queue_wait_ns\": " << enumeration.queue_wait_ns_
                 << ",\n    \"graph_owned_array_bytes\": " << data_.residentGraphBytes()
                 << ",\n    \"incoming_index_bytes\": " << data_.incomingIndexBytes()
                 << ",\n    \"candidate_scan_fallbacks\": " << enumeration.candidate_scan_fallbacks_
                 << ",\n    \"failure_cache_bytes\": " << enumeration.pruning_stats_.failure_bytes
                 << ",\n    \"candidate_cache_hits\": " << (parameters.lazy_candidates ? std::to_string(enumeration.candidate_cache_hits_) : "null")
                 << ",\n    \"candidate_shared_hits\": " << (parameters.lazy_candidates ? std::to_string(enumeration.candidate_shared_hits_) : "null")
                 << ",\n    \"candidate_intersections\": " << (parameters.lazy_candidates ? std::to_string(enumeration.intersection_count_) : "null")
                 << ",\n    \"peak_candidate_buffer_bytes\": " << (parameters.lazy_candidates ? std::to_string(enumeration.peak_candidate_buffer_bytes_) : "null")
                 << ",\n    \"equivalence_groups\": " << enumeration.equivalence_groups_
                 << ",\n    \"equivalence_pruned_prefixes\": " << enumeration.equivalence_pruned_prefixes_
                 << ",\n    \"equivalence_expanded_matches\": " << enumeration.equivalence_expanded_matches_
                 << ",\n    \"states\": " << enumeration.state_count_ << "\n  }\n}\n";
        }
        out_.close();
        // Atomic, and refuses to overwrite another run's completed result.
        fs::create_hard_link(partial_, path_);
        fs::remove(partial_);
    }
    void recordWallSeconds(double seconds) {
        std::ostringstream value;
        value << std::fixed << std::setprecision(9) << std::setw(32) << seconds;
        const std::string encoded = value.str();
        if (encoded.size() != 32) throw std::runtime_error("Wall time exceeds reserved field width");
        std::fstream file;
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(path_, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(wall_position_);
        file.write(encoded.data(), encoded.size());
        file.close();
    }
};

int main(int argc, char** argv) {
    try {
        Parameters parameters = parseArgs(argc, argv);
        applyHeapLimit(parameters.heap_limit_mb);
        const fs::path output = parameters.output.empty() ? defaultOutput(parameters.data, parameters.summary_only) : fs::path(parameters.output);
        if (fs::exists(output) || fs::exists(output.string() + ".part"))
            throw std::runtime_error("Result file already exists: " + output.string());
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
        enumeration.failure_cache_capacity = parameters.failure_cache;
        enumeration.filter_budget = parameters.filter_budget;
        enumeration.work_stealing = parameters.stealing;
        enumeration.enable_successor_equivalence = parameters.successor_equivalence;
        std::cout << "Output mode: " << (parameters.summary_only ? "summary CSV (no mappings)" : "full mapping JSON") << '\n';
        std::cout << "Start Querying" << std::endl;
        enumeration.match(&query, "nd", parameters.count_limit, parameters.time_limit);
        const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        result.finish(enumeration, parameters, loading, wall);
        const double wall_finished = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        result.recordWallSeconds(wall_finished);
        std::cout << "========== RESULT INFO ============\n"
                  << "Results #:" << enumeration.emb_count_ << '\n'
                  << "Total Query Time (s):\t" << enumeration.query_time_ << '\n'
                  << "Wall Time including finish (s):\t" << wall_finished << '\n'
                  << "Enumeration Time (s):\t" << enumeration.enumeration_time_ << '\n'
                  << "Preprocessing Time (s):\t" << enumeration.preprocessing_time_ << '\n'
                  << "Ordering Time (s):\t" << enumeration.ordering_time_ << '\n'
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
                  << "Status: " << (enumeration.timed_out_ ? "time_limit_reached" :
                      (parameters.count_limit && enumeration.emb_count_ >= *parameters.count_limit ? "count_limit_reached" : "completed")) << '\n'
                  << "Result file: " << fs::absolute(output).string() << std::endl;
        return 0;
    } catch (const std::bad_alloc&) {
        std::cerr << "Error: allocation failed or heap limit reached; no completed result was published" << std::endl;
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << std::endl;
        return 1;
    }
}
