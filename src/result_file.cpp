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
             << ",\n  \"candidate_mode\": " << jsonString(parameters.lazy_candidates ? "lazy" : "eager")
             << ",\n  \"forward_check_enabled\": " << (parameters.forward_check ? "true" : "false")
             << ",\n  \"hall_check_enabled\": " << (parameters.hall_check ? "true" : "false")
             << ",\n  \"containment_check_enabled\": " << (parameters.containment_check ? "true" : "false")
             << ",\n  \"csr_buffer_budget_bytes\": " << uint64_t(parameters.csr_buffer_mb) * 1024 * 1024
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
    struct Counter { const char* key; const char* label; uint64_t value; const char* unit; bool lazy_only = false; };
    const Counter counters[] = {
        {"filter_pruned_prefixes", "Số prefix bị bộ lọc loại (tổng)", enumeration.forward_pruned_, "prefix"},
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
        {"failure_cache_resets", "Số lần xóa failure cache", enumeration.pruning_stats_.failure_resets, "lần"},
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
        {"graph_owned_array_bytes", "Ước lượng mảng graph trong RAM", data_.residentGraphBytes(), "byte"},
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
        row("Chế độ ứng viên", parameters.lazy_candidates ? "lazy" : "eager");
        row("Forward checking", parameters.forward_check ? "on" : "off");
        row("Hall checking", parameters.hall_check ? "on" : "off");
        row("Containment checking", parameters.containment_check ? "on" : "off");
        row("Ngân sách CSR buffer", uint64_t(parameters.csr_buffer_mb) * 1024 * 1024, "byte");
        row("Arc checking", parameters.arc_check ? "on" : "off");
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
        for (const auto& counter : counters) row(counter.label, counter.value, counter.unit);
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
            if (counter.lazy_only && !parameters.lazy_candidates) out_ << "null";
            else out_ << counter.value;
        }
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
