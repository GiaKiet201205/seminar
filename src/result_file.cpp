#include "result_file.h"
#include "runtime_metrics.h"
#include "subgraph_enumeration.h"
#include <charconv>
#include <cerrno>
#include <fcntl.h>
#include <iomanip>
#include <sstream>
#include <unistd.h>

namespace fs = std::filesystem;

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

static std::string csvString(const std::string& value) {
    std::string escaped = "\"";
    for (char c : value) {
        if (c == '"') escaped += '"';
        escaped += c;
    }
    return escaped + '"';
}

ResultFile::ResultFile(const fs::path& path, const Parameters& parameters, const Graph& data, const Graph& query)
    : path_(path), partial_(path.string() + ".part"), data_(data), query_(query) {
    if (fs::exists(path_) || fs::exists(partial_)) throw std::runtime_error("Result file already exists: " + path_.string());
    if (!path_.parent_path().empty()) fs::create_directories(path_.parent_path());
    int descriptor = ::open(partial_.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (descriptor < 0)
        throw fs::filesystem_error("Cannot reserve result file", partial_, std::error_code(errno, std::generic_category()));
    ::close(descriptor);
    try {
        out_.rdbuf()->pubsetbuf(buffer_.data(), buffer_.size());
        out_.exceptions(std::ios::badbit | std::ios::failbit);
        out_.open(partial_, std::ios::binary);
        if (parameters.summary_only) return;
        out_ << std::setprecision(9)
             << "{\n  \"schema_version\": 1,\n  \"data_file\": " << jsonString(fs::absolute(parameters.data).string())
             << ",\n  \"query_file\": " << jsonString(parameters.query.empty() ? "builtin:path3" : fs::absolute(parameters.query).string())
             << ",\n  \"input_format\": " << jsonString(data.getInputFormat())
             << ",\n  \"directed\": true,\n  \"matching\": \"injective_non_induced\","
             << "\n  \"edge_labels_supported\": false,\n  \"match_counter_bits\": 64,\n  \"count_overflow_policy\": \"fail_without_complete_result\","
             << "\n  \"data_vertices\": " << data.getVerticesCount()
             << ",\n  \"data_arcs\": " << data.getEdgesCount()
             << ",\n  \"query_vertices\": " << query.getVerticesCount()
             << ",\n  \"query_arcs\": " << query.getEdgesCount()
             << ",\n  \"clique_count_mode\": " << jsonString(parameters.clique_count ? "auto" : "off")
             << ",\n  \"star_count_mode\": " << jsonString(parameters.star_count ? "auto" : "off")
             << ",\n  \"candidate_mode\": " << jsonString(parameters.lazy_candidates ? "lazy" : "eager")
             << ",\n  \"forward_check_enabled\": " << (parameters.forward_check ? "true" : "false")
             << ",\n  \"hall_check_enabled\": " << (parameters.hall_check ? "true" : "false")
             << ",\n  \"containment_check_enabled\": " << (parameters.containment_check ? "true" : "false")
             << ",\n  \"csr_buffer_budget_bytes\": " << uint64_t(parameters.csr_buffer_mb) * 1024 * 1024
             << ",\n  \"arc_check_enabled\": " << (parameters.arc_check ? "true" : "false")
             << ",\n  \"pruning_metrics_version\": 2"
             << ",\n  \"forward_pruned_scope\": \"empty domains only; filter_pruned_prefixes includes failure, arc, hall and containment\""
             << ",\n  \"states_scope\": \"candidate attempts after retained-domain membership, before remaining constraint/canonical checks; not valid prefix count\""
             << ",\n  \"forward_candidate_visits_scope\": \"lookahead domain entries examined, may revisit values across prefixes; not unique vertices\""
             << ",\n  \"failure_cache_policy\": " << jsonString(parameters.adaptive_failure ? "adaptive" : "fixed")
             << ",\n  \"candidate_cache_policy\": \"one_entry_per_depth_per_provider; no_global_lru; serial_forward_domain_handoff\""
             << ",\n  \"peak_rss_scope\": \"process high-water RSS including resident mmap pages\""
             << ",\n  \"memory_snapshot_scope\": \"after workers finish, before summary output; not a breakdown of peak RSS\""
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
    } catch (...) {
        if (out_.is_open()) { try { out_.close(); } catch (...) {} }
        std::error_code ignored;
        fs::remove(partial_, ignored);
        throw;
    }
}

ResultFile::~ResultFile() {
    if (out_.is_open()) {
        try { out_.close(); } catch (...) {}
    }
    std::error_code ignored;
    fs::remove(partial_, ignored);
}

void ResultFile::append(const std::vector<Vertex>& mapping) {
    appendBatch(mapping.data(), 1, mapping.size());
}

void ResultFile::appendBatch(const Vertex* rows, size_t count, size_t width) {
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

const char* resultStatus(const SubgraphEnum& enumeration, const Parameters& parameters) noexcept {
    if (enumeration.timed_out_) return "time_limit_reached";
    if (parameters.count_limit && enumeration.emb_count_ >= *parameters.count_limit) return "count_limit_reached";
    return "completed";
}

void ResultFile::finish(const SubgraphEnum& enumeration, const Parameters& parameters, double loading, double wall) {
    if (!parameters.summary_only && rows_ != enumeration.emb_count_)
        throw std::runtime_error("Exported mapping count mismatch");
    const char* status = resultStatus(enumeration, parameters);
    // One registry feeds both formats, so new counters cannot silently be
    // omitted from CSV while remaining visible only in JSON.
    const auto pool = data_.csrBufferStats();
    const auto memory = memorySnapshot(data_.mappedAddress(), data_.mappedFileBytes());
    const uint64_t candidate_requests = enumeration.candidate_computations_ + enumeration.candidate_cache_hits_;
    const uint64_t forward_requests = enumeration.forward_candidate_computations_ + enumeration.forward_cache_hits_;
    struct Counter { const char* key; const char* label; uint64_t value; const char* unit; bool lazy_only = false; bool available = true; };
    const Counter counters[] = {
        {"reciprocal_triangle_used", "Dùng đếm tam giác hai chiều", enumeration.triangle_count_stats_.used, "bool"},
        {"reciprocal_triangle_roots", "Số đỉnh gốc xét khi đếm tam giác", enumeration.triangle_count_stats_.roots, "đỉnh"},
        {"reciprocal_triangle_arc_visits", "Số lượt quét cạnh ra khi đếm tam giác", enumeration.triangle_count_stats_.outgoing_arc_visits, "lượt"},
        {"reciprocal_triangle_reverse_checks", "Số kiểm tra cạnh đối ứng khi đếm tam giác", enumeration.triangle_count_stats_.reciprocal_checks, "lần"},
        {"reciprocal_triangle_oriented_edges", "Số cạnh hai chiều định hướng đã xét", enumeration.triangle_count_stats_.oriented_edges, "cạnh"},
        {"reciprocal_triangle_intersections", "Số giao hàng xóm khi đếm tam giác", enumeration.triangle_count_stats_.intersections, "phép giao"},
        {"reciprocal_triangle_unique", "Số bộ ba tam giác hai chiều không thứ tự", enumeration.triangle_count_stats_.unique_triangles, "bộ ba"},
        {"reciprocal_triangle_streamed_roots", "Số gốc đếm tam giác dùng fallback không bộ đệm", enumeration.triangle_count_stats_.streamed_roots, "đỉnh"},
        {"reciprocal_triangle_workspace_peak_bytes", "Bộ đệm đếm tam giác cao nhất", enumeration.triangle_count_stats_.peak_workspace_bytes, "byte"},
        {"star_formula_used", "Dùng công thức đếm sao", enumeration.star_count_stats_.used, "bool"},
        {"star_incoming_leaves", "Số lá yêu cầu cạnh vào tâm", enumeration.star_count_stats_.incoming_leaves, "đỉnh"},
        {"star_outgoing_leaves", "Số lá yêu cầu cạnh ra từ tâm", enumeration.star_count_stats_.outgoing_leaves, "đỉnh"},
        {"star_mutual_leaves", "Số lá yêu cầu cạnh hai chiều", enumeration.star_count_stats_.mutual_leaves, "đỉnh"},
        {"star_centers_checked", "Số tâm xét khi đếm sao", enumeration.star_count_stats_.centers, "đỉnh"},
        {"star_centers_with_matches", "Số tâm sao có ánh xạ", enumeration.star_count_stats_.nonzero_centers, "đỉnh"},
        {"star_incoming_arc_visits", "Số cạnh quét để tính bậc vào", enumeration.star_count_stats_.incoming_arc_visits, "cạnh"},
        {"star_outgoing_arc_visits", "Số cạnh ra quét khi đếm sao", enumeration.star_count_stats_.outgoing_arc_visits, "cạnh"},
        {"star_reciprocal_checks", "Số kiểm tra cạnh đối ứng khi đếm sao", enumeration.star_count_stats_.reciprocal_checks, "lần"},
        {"star_counter_peak_bytes", "Bộ đệm bộ đếm sao cao nhất", enumeration.star_count_stats_.counter_peak_bytes, "byte"},
        {"forward_unaffected_domains_skipped", "Số miền forward bỏ qua vì không bị ảnh hưởng", enumeration.pruning_stats_.unaffected_domains_skipped, "miền"},
        {"forward_existence_early_exits", "Số miền forward dừng sau support đầu tiên", enumeration.pruning_stats_.existence_early_exits, "miền"},
        {"forward_terminal_buffer_peak_bytes", "Bộ đệm tái dùng biến cuối cao nhất (cộng worker)", enumeration.pruning_stats_.terminal_buffer_peak_bytes, "byte"},
        {"forward_terminal_domains_materialized", "Số miền biến cuối được forward lọc đầy đủ", enumeration.pruning_stats_.terminal_domains_materialized, "miền"},
        {"forward_to_dfs_handoffs", "Số miền chuyển trực tiếp từ forward sang DFS", enumeration.forward_domain_handoffs_, "miền"},
        {"forward_domain_values_reused", "Số giá trị miền chuyển trực tiếp cho DFS", enumeration.forward_domain_values_reused_, "giá trị"},
        {"current_rss_bytes", "RSS hiện tại (snapshot cuối)", memory.rss, "byte", false, memory.process_available},
        {"current_rss_anon_bytes", "RSS anonymous hiện tại", memory.anonymous, "byte", false, memory.process_available},
        {"current_rss_file_bytes", "RSS file-backed hiện tại (gồm mmap)", memory.file, "byte", false, memory.process_available},
        {"current_rss_shmem_bytes", "RSS shared-memory hiện tại", memory.shared, "byte", false, memory.process_available},
        {"graph_mapped_file_bytes", "Kích thước file graph mmap (không phải RAM)", data_.mappedFileBytes(), "byte"},
        {"graph_mapped_rss_bytes", "RSS vùng graph mmap hiện tại", memory.graph_rss, "byte", false, memory.graph_available},
        {"graph_mapped_pss_bytes", "PSS vùng graph mmap hiện tại", memory.graph_pss, "byte", false, memory.graph_available},
        {"failure_cache_slots", "Số slot failure cache cấp phát ban đầu (tổng worker)", enumeration.pruning_stats_.failure_slots, "slot"},
        {"peak_failure_cache_bytes", "Bộ nhớ failure cache cấp phát cao nhất (cộng worker)", enumeration.pruning_stats_.peak_failure_bytes, "byte"},
        {"failure_cache_lookups", "Số lookup failure cache", enumeration.pruning_stats_.failure_lookups, "lần"},
        {"failure_cache_misses", "Số miss failure cache", enumeration.pruning_stats_.failure_misses, "lần"},
        {"failure_cache_auto_disabled_workers", "Số worker tự ngừng failure cache do không có hit", enumeration.pruning_stats_.failure_auto_disabled, "worker"},
        {"containment_skipped_prefixes", "Số prefix bỏ qua containment theo cấu trúc suffix", enumeration.pruning_stats_.containment_skipped_prefixes, "prefix"},
        {"arc_skipped_prefixes", "Số prefix bỏ qua AC theo độ sâu/cấu trúc suffix", enumeration.pruning_stats_.arc_skipped_prefixes, "prefix"},
        {"candidate_cache_lookups", "Số lookup cache ứng viên (DFS+forward)", candidate_requests, "lần", true},
        {"dfs_candidate_computations", "Số lần tính ứng viên DFS", enumeration.dfs_candidate_computations_, "lần", true},
        {"dfs_candidate_cache_hits", "Số cache hit ứng viên DFS", enumeration.dfs_candidate_cache_hits_, "lần", true},
        {"forward_candidate_computations", "Số lần tính ứng viên forward", enumeration.forward_candidate_computations_, "lần", true},
        {"forward_candidate_cache_lookups", "Số lookup cache ứng viên forward", forward_requests, "lần", true},
        {"filter_pruned_prefixes", "Số prefix bị bộ lọc loại (tổng)", enumeration.filter_pruned_, "prefix"},
        {"empty_domain_pruned_prefixes", "Số prefix có miền rỗng", enumeration.pruning_stats_.empty_domain_pruned, "prefix"},
        {"arc_values_removed", "Số giá trị bị AC loại", enumeration.pruning_stats_.arc_values_removed, "giá trị"},
        {"containment_values_removed", "Số giá trị bị containment loại", enumeration.pruning_stats_.containment_values_removed, "giá trị"},
        {"worker_threads", "Số luồng", parameters.lazy_candidates ? enumeration.worker_threads_used_ : 1, "luồng"},
        {"active_workers", "Số worker hoạt động", enumeration.active_workers_, "luồng"},
        {"tasks_created", "Số task tạo", enumeration.tasks_created_, "task"},
        {"tasks_processed", "Số task xử lý", enumeration.tasks_processed_, "task"},
        {"tasks_completed", "Số task hoàn tất", enumeration.tasks_completed_, "task"},
        {"tasks_split", "Số task chia thêm", enumeration.tasks_split_, "task"},
        {"peak_queued_tasks", "Số task trong hàng đợi cao nhất", enumeration.peak_queued_tasks_, "task"},
        {"result_batches", "Số batch kết quả", enumeration.result_batches_, "batch"},
        {"candidate_computations", "Số lần tính ứng viên", enumeration.candidate_computations_, "lần", true},
        {"forward_checks", "Số kiểm tra forward", enumeration.forward_checks_, "lần"},
        {"forward_pruned_prefixes", "Số prefix bị forward loại", enumeration.forward_pruned_, "prefix"},
        {"forward_candidate_visits", "Số ứng viên xét khi forward", enumeration.forward_candidate_visits_, "ứng viên"},
        {"forward_intersections", "Số phép giao forward", enumeration.forward_intersections_, "phép giao"},
        {"forward_cache_hits", "Số cache hit forward", enumeration.forward_cache_hits_, "lần"},
        {"failure_cache_hits", "Số failure cache hit", enumeration.pruning_stats_.failure_hits, "lần"},
        {"failure_cache_inserts", "Số mục failure đã lưu", enumeration.pruning_stats_.failure_inserts, "mục"},
        {"failure_cache_resets", "Số lần thay thế slot failure cache", enumeration.pruning_stats_.failure_resets, "lần"},
        {"peak_failure_entries", "Failure cache cao nhất", enumeration.pruning_stats_.peak_failure_entries, "mục"},
        {"hall_checks", "Số kiểm tra Hall", enumeration.pruning_stats_.hall_checks, "lần"},
        {"hall_pruned_prefixes", "Số prefix bị Hall loại", enumeration.pruning_stats_.hall_pruned, "prefix"},
        {"containment_checks", "Số kiểm tra containment", enumeration.pruning_stats_.containment_checks, "lần"},
        {"containment_pruned_prefixes", "Số prefix bị containment loại", enumeration.pruning_stats_.containment_pruned, "prefix"},
        {"arc_max_depth", "Độ sâu AC tối đa", parameters.arc_max_depth, "tầng"},
        {"dfs_variables", "Số biến DFS", enumeration.dfs_variables_, "biến"},
        {"csr_buffer_bytes", "CSR buffer hiện tại", pool.bytes, "byte"},
        {"csr_buffer_peak_bytes", "CSR buffer cao nhất", pool.peak, "byte"},
        {"csr_buffer_hits", "CSR buffer hit", pool.hits, "lần"},
        {"csr_buffer_misses", "CSR buffer miss", pool.misses, "lần"},
        {"csr_buffer_evictions", "CSR buffer eviction", pool.evictions, "lần"},
        {"arc_checks", "Số kiểm tra arc", enumeration.pruning_stats_.arc_checks, "lần"},
        {"arc_pruned_prefixes", "Số prefix bị arc loại", enumeration.pruning_stats_.arc_pruned, "prefix"},
        {"filter_budget_skips", "Số lần hết ngân sách filter", enumeration.pruning_stats_.budget_skips, "lần"},
        {"peak_domain_values", "Số giá trị domain cao nhất", enumeration.pruning_stats_.peak_domain_values, "giá trị"},
        {"stolen_tasks", "Số task lấy từ worker khác", enumeration.stolen_tasks_, "task"},
        {"queue_wait_ns", "Thời gian chờ hàng đợi cộng dồn", enumeration.queue_wait_ns_, "ns"},
        {"graph_owned_array_bytes", "Ước lượng mảng graph cấp phát (không gồm mmap)", data_.ownedGraphArrayBytes(), "byte"},
        {"incoming_index_bytes", "Dung lượng incoming CSR", data_.incomingIndexBytes(), "byte"},
        {"candidate_scan_fallbacks", "Số lần chuyển sang scan ứng viên", enumeration.candidate_scan_fallbacks_, "lần"},
        {"failure_cache_bytes", "Bộ nhớ failure cache", enumeration.pruning_stats_.failure_bytes, "byte"},
        {"candidate_cache_hits", "Số lần tái sử dụng ứng viên", enumeration.candidate_cache_hits_, "lần", true},
        {"candidate_shared_hits", "Số lần chia sẻ ứng viên", enumeration.candidate_shared_hits_, "lần", true},
        {"candidate_intersections", "Số phép giao ứng viên", enumeration.intersection_count_, "phép giao"},
        {"peak_candidate_buffer_bytes", "Bộ đệm ứng viên cao nhất", enumeration.peak_candidate_buffer_bytes_, "byte", true},
        {"equivalence_groups", "Số nhóm tương đương", enumeration.equivalence_groups_, "nhóm"},
        {"equivalence_pruned_prefixes", "Số prefix tương đương bị loại", enumeration.equivalence_pruned_prefixes_, "prefix"},
        {"equivalence_expanded_matches", "Số ánh xạ sinh lại từ tương đương", enumeration.equivalence_expanded_matches_, "ánh xạ"},
        {"states", "Số trạng thái DFS (states)", uint64_t(enumeration.state_count_), "trạng thái"},
    };
    if (parameters.summary_only) {
        out_ << "Thông số,Giá trị,Đơn vị\n";
        auto row = [&](const char* label, const auto& value, const char* unit = "") {
            std::ostringstream formatted;
            formatted << std::setprecision(9) << value;
            out_ << csvString(label) << ',' << csvString(formatted.str()) << ',' << csvString(unit) << '\n';
        };
        row("Phiên bản schema", 1);
        row("Phiên bản metric pruning", 2);
        row("Phạm vi forward prune", "Chỉ prefix có miền ứng viên rỗng; tổng bộ lọc gồm thêm failure, AC, Hall và containment");
        row("Phạm vi states", "Ứng viên thử sau membership miền đã lọc, trước kiểm tra ràng buộc/canonical còn lại; không phải số prefix hợp lệ");
        row("Phạm vi ứng viên xét khi forward", "Lượt quét phần tử miền lookahead, có thể xét lại cùng giá trị ở prefix khác; không phải số đỉnh phân biệt");
        row("Định dạng đầu vào", data_.getInputFormat());
        row("Kiểu ánh xạ", "injective_non_induced");
        row("Có hướng", "true");
        row("Hỗ trợ nhãn cạnh", "false");
        row("Số bit bộ đếm ánh xạ", 64, "bit");
        row("Chính sách tràn bộ đếm", "fail_without_complete_result");
        row("Successor equivalence", parameters.successor_equivalence ? "on" : "off");
        row("Ngưỡng chia task", parameters.split_threshold, "ứng viên");
        row("Số hàng mỗi batch", parameters.result_buffer_rows, "hàng");
        row("Dữ liệu", fs::absolute(parameters.data).string());
        row("Mẫu truy vấn", parameters.query.empty() ? "builtin:path3" : fs::absolute(parameters.query).string());
        row("Số đỉnh dữ liệu", data_.getVerticesCount(), "đỉnh");
        row("Số cạnh có hướng dữ liệu", data_.getEdgesCount(), "cạnh");
        row("Số đỉnh truy vấn", query_.getVerticesCount(), "đỉnh");
        row("Số cạnh truy vấn", query_.getEdgesCount(), "cạnh");
        row("Phương pháp đếm", enumeration.counting_strategy_);
        row("Chế độ đếm clique", parameters.clique_count ? "auto" : "off");
        row("Chế độ đếm sao", parameters.star_count ? "auto" : "off");
        row("Phạm vi phương pháp đếm sao", "Công thức chỉ dùng khi summary không giới hạn; không chạy DFS/bộ lọc/SE trong nhánh này");
        row("Chế độ ứng viên", parameters.lazy_candidates ? "lazy" : "eager");
        row("Forward checking", parameters.forward_check ? "on" : "off");
        row("Hall checking", parameters.hall_check ? "on" : "off");
        row("Containment checking", parameters.containment_check ? "on" : "off");
        row("Ngân sách CSR buffer", uint64_t(parameters.csr_buffer_mb) * 1024 * 1024, "byte");
        row("Arc checking", parameters.arc_check ? "on" : "off");
        row("Chính sách failure cache", parameters.adaptive_failure ? "adaptive" : "fixed");
        row("Cache ứng viên", "one_entry_per_depth_per_provider; no_global_lru; serial_forward_domain_handoff");
        row("Phạm vi RAM cao nhất", "Peak RSS toàn tiến trình, bao gồm các trang mmap resident");
        row("Phạm vi snapshot bộ nhớ", "Sau khi worker kết thúc, trước khi ghi thống kê; không phải phân rã peak RSS");
        row("Phạm vi mảng graph cấp phát", "Ước lượng payload mảng; không gồm mmap resident, hash-map nodes, allocator, pool hoặc bộ nhớ worker");
        row("Dung lượng failure cache", parameters.failure_cache, "mục/worker");
        row("Ngân sách filter", parameters.filter_budget, "bước/prefix");
        row("Scheduler", parameters.stealing ? "steal" : "shared");
        row("Lưu trữ graph", parameters.mmap_graph ? "mmap" : "memory");
        row("Chế độ incoming", parameters.scan_incoming ? "scan" : "memory");
        row("Ngân sách mảng làm việc", uint64_t(parameters.workspace_mb) * 1024 * 1024, "byte");
        row("Giới hạn heap thực tế", heapLimitBytes(), "byte");
        row("Giới hạn kết quả", parameters.count_limit ? std::to_string(*parameters.count_limit) : "Không giới hạn", "ánh xạ");
        row("Giới hạn thời gian", parameters.time_limit ? std::to_string(*parameters.time_limit) : "Không giới hạn", "giây");
        row("Trạng thái", status);
        row("Đã tìm hết", std::string(status) == "completed" ? "true" : "false");
        row("Tổng số ánh xạ", enumeration.emb_count_, "ánh xạ");
        row("Chế độ xuất kết quả", "summary (chỉ thống kê)");
        row("Số ánh xạ ghi ra đĩa", 0, "ánh xạ");
        row("Phạm vi thời gian truy vấn", "Chuẩn bị query và liệt kê/đếm; không gồm nạp graph hay ghi CSV cuối");
        for (const auto& counter : counters) {
            if (counter.available) row(counter.label, counter.value, counter.unit);
            else row(counter.label, "unavailable", counter.unit);
        }
        auto rate = [&](const char* label, uint64_t hits, uint64_t lookups) {
            if (lookups) row(label, 100.0 * hits / lookups, "%");
            else row(label, "unavailable", "%");
        };
        rate("Tỷ lệ hit failure cache", enumeration.pruning_stats_.failure_hits, enumeration.pruning_stats_.failure_lookups);
        rate("Tỷ lệ hit cache ứng viên (DFS+forward)", enumeration.candidate_cache_hits_, candidate_requests);
        rate("Tỷ lệ reuse miền (cache hit + handoff)", enumeration.candidate_cache_hits_ + enumeration.forward_domain_handoffs_,
             candidate_requests + enumeration.forward_domain_handoffs_);
        rate("Tỷ lệ hit cache ứng viên forward", enumeration.forward_cache_hits_, forward_requests);
        auto depths = [&](const char* label, const std::vector<uint64_t>& values) {
            std::ostringstream text;
            for (size_t d = 1; d < values.size(); ++d) {
                if (d > 1) text << ';';
                text << d << ':' << values[d];
            }
            row(label,text.str(),"depth:count");
        };
        depths("Số frame DFS theo depth", enumeration.dfs_frames_by_depth_);
        depths("Số states DFS theo depth", enumeration.dfs_states_by_depth_);
        depths("Số binding hợp lệ theo depth", enumeration.dfs_bindings_by_depth_);
        depths("Cache hit DFS theo depth", enumeration.dfs_hits_by_depth_);
        depths("Cache miss DFS theo depth", enumeration.dfs_computations_by_depth_);
        depths("Cache hit forward theo depth", enumeration.forward_hits_by_depth_);
        depths("Cache miss forward theo depth", enumeration.forward_computations_by_depth_);
        row("Tỷ lệ states/matches", enumeration.emb_count_
            ? double(enumeration.state_count_) / enumeration.emb_count_ : 0.0);
        row("Thời gian nạp dữ liệu", loading, "giây");
        row("Thời gian truy vấn", enumeration.query_time_, "giây");
        row("Thời gian liệt kê", enumeration.enumeration_time_, "giây");
        row("Thời gian tiền xử lý", enumeration.preprocessing_time_, "giây");
        row("Thời gian lập thứ tự", enumeration.ordering_time_, "giây");
        row("Thời gian trước khi hoàn tất file", wall, "giây");
        row("Phạm vi wall_seconds", "Đến sau finish: đóng file tạm; chưa gồm cập nhật ô thời gian, công bố file, fsync hoặc hủy graph");
        out_ << csvString("Tổng thời gian chạy") << ",\"";
        wall_position_ = out_.tellp();
        out_ << std::setw(32) << "" << "\",\"giây\"\n";
        row("RAM cao nhất", peakRssBytes(), "byte");
    } else {
        out_ << "\n  ],\n  \"summary\": {\n    \"status\": " << jsonString(status)
             << ",\n    \"counting_strategy\": " << jsonString(enumeration.counting_strategy_)
             << ",\n    \"complete\": " << (std::string(status) == "completed" ? "true" : "false")
             << ",\n    \"match_count\": " << rows_
             << ",\n    \"loading_seconds\": " << loading
             << ",\n    \"query_seconds\": " << enumeration.query_time_
             << ",\n    \"enumeration_seconds\": " << enumeration.enumeration_time_
             << ",\n    \"preprocessing_seconds\": " << enumeration.preprocessing_time_
             << ",\n    \"ordering_seconds\": " << enumeration.ordering_time_
             << ",\n    \"wall_before_finish_seconds\": " << wall
             << ",\n    \"wall_seconds_scope\": \"through_finish_close_excluding_timing_patch_publication_fsync_and_graph_destruction\""
             << ",\n    \"wall_seconds\": ";
        wall_position_ = out_.tellp();
        out_ << std::setw(32) << "null"
             << ",\n    \"peak_rss_bytes\": " << peakRssBytes();
        for (const auto& counter : counters) {
            out_ << ",\n    " << jsonString(counter.key) << ": ";
            if (!counter.available || (counter.lazy_only && !parameters.lazy_candidates)) out_ << "null";
            else out_ << counter.value;
        }
        auto rate = [&](const char* key, uint64_t hits, uint64_t lookups) {
            out_ << ",\n    " << jsonString(key) << ": ";
            if (lookups) out_ << double(hits) / lookups;
            else out_ << "null";
        };
        rate("failure_cache_hit_rate", enumeration.pruning_stats_.failure_hits, enumeration.pruning_stats_.failure_lookups);
        rate("candidate_cache_hit_rate", enumeration.candidate_cache_hits_, candidate_requests);
        rate("candidate_domain_reuse_rate", enumeration.candidate_cache_hits_ + enumeration.forward_domain_handoffs_,
             candidate_requests + enumeration.forward_domain_handoffs_);
        rate("forward_candidate_cache_hit_rate", enumeration.forward_cache_hits_, forward_requests);
        out_ << ",\n    \"candidate_cache_by_depth\": [";
        for (size_t d = 1; d < enumeration.dfs_hits_by_depth_.size(); ++d) {
            if (d > 1) out_ << ',';
            out_ << "{\"depth\":" << d
                 << ",\"query_vertex\":" << query_.getOriginalVertexId(enumeration.order_[d])
                 << ",\"dfs_frames\":" << enumeration.dfs_frames_by_depth_[d]
                 << ",\"dfs_states\":" << enumeration.dfs_states_by_depth_[d]
                 << ",\"valid_bindings\":" << enumeration.dfs_bindings_by_depth_[d]
                 << ",\"dfs_hits\":" << enumeration.dfs_hits_by_depth_[d]
                 << ",\"dfs_misses\":" << enumeration.dfs_computations_by_depth_[d]
                 << ",\"forward_hits\":" << enumeration.forward_hits_by_depth_[d]
                 << ",\"forward_misses\":" << enumeration.forward_computations_by_depth_[d] << '}';
        }
        out_ << ']';
        out_ << "\n  }\n}\n";
    }
    out_.close();
}

void ResultFile::publish(double seconds) {
    std::ostringstream value;
    value << std::fixed << std::setprecision(9) << std::setw(32) << seconds;
    const std::string encoded = value.str();
    if (encoded.size() != 32) throw std::runtime_error("Wall time exceeds reserved field width");
    std::fstream file;
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file.open(partial_, std::ios::in | std::ios::out | std::ios::binary);
    file.seekp(wall_position_);
    file.write(encoded.data(), encoded.size());
    file.close();
    // Atomic and exclusive: an unfinished result never occupies the final name.
    fs::create_hard_link(partial_, path_);
    fs::remove(partial_);
}

namespace {
bool writeText(int descriptor, const char* text) noexcept {
    size_t remaining = std::char_traits<char>::length(text);
    while (remaining) {
        ssize_t count = ::write(descriptor, text, remaining);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        text += count;
        remaining -= count;
    }
    return true;
}

bool writeJsonText(int descriptor, const char* text) noexcept {
    if (!writeText(descriptor, "\"")) return false;
    for (const unsigned char* c = reinterpret_cast<const unsigned char*>(text); *c; ++c) {
        char encoded[7]{};
        if (*c == '"' || *c == '\\') { encoded[0] = '\\'; encoded[1] = *c; }
        else if (*c < 32) {
            constexpr char hex[] = "0123456789abcdef";
            encoded[0] = '\\'; encoded[1] = 'u'; encoded[2] = encoded[3] = '0';
            encoded[4] = hex[*c >> 4]; encoded[5] = hex[*c & 15];
        } else encoded[0] = *c;
        if (!writeText(descriptor, encoded)) return false;
    }
    return writeText(descriptor, "\"");
}
}

void reportFailure(const char* error_path, const char* status, const char* message, bool result_published) noexcept {
    writeText(STDERR_FILENO, "Error ["); writeText(STDERR_FILENO, status);
    writeText(STDERR_FILENO, "]: "); writeText(STDERR_FILENO, message); writeText(STDERR_FILENO, "\n");
    if (!error_path || !*error_path) return;
    int descriptor = ::open(error_path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (descriptor < 0) return;
    bool success = writeText(descriptor, "{\n  \"schema_version\": 1,\n  \"status\": ") &&
        writeJsonText(descriptor, status) &&
        writeText(descriptor, ",\n  \"complete\": false,\n  \"result_published\": ") &&
        writeText(descriptor, result_published ? "true" : "false") &&
        writeText(descriptor, ",\n  \"message\": ") &&
        writeJsonText(descriptor, message) && writeText(descriptor, "\n}\n");
    if (::close(descriptor) != 0) success = false;
    if (!success) ::unlink(error_path);
}
