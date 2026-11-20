#pragma once
#include "run_options.h"
#include <filesystem>
#include <fstream>
#include <mutex>
#include <vector>

class Graph;
class SubgraphEnum;

// Streaming output with exclusive publication after successful finalization.
class ResultFile {
    std::filesystem::path path_, partial_;
    std::vector<char> buffer_ = std::vector<char>(1024 * 1024);
    std::ofstream out_;
    uint64_t rows_ = 0;
    std::mutex write_mutex_;
    std::streampos wall_position_;
    const Graph& data_;
    const Graph& query_;
public:
    ResultFile(const std::filesystem::path& path, const Parameters& parameters,
               const Graph& data, const Graph& query);
    ~ResultFile();
    void append(const std::vector<Vertex>& mapping);
    void appendBatch(const Vertex* rows, size_t count, size_t width);
    void finish(const SubgraphEnum& enumeration, const Parameters& parameters, double loading, double wall);
    void publish(double seconds);
};

const char* resultStatus(const SubgraphEnum& enumeration, const Parameters& parameters) noexcept;

// Best effort, allocation-free application code for reporting even bad_alloc.
// error_path is prepared before applying the heap limit; existing files stay intact.
void reportFailure(const char* error_path, const char* status, const char* message, bool result_published = false) noexcept;
