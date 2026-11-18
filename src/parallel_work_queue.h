#pragma once
#include "../configuration/config.h"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <vector>

struct SearchTask {
    // Fixed query depths 1..prefix.size(), followed by a half-open candidate range.
    std::vector<Vertex> prefix;
    uint32_t begin = 0, end = 0;
};

// Bounded MPMC queue with lazy root-range production and DFS suffix donation.
class SearchTaskQueue {
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<SearchTask> queue_;
    std::vector<std::deque<SearchTask>> local_;
    bool stealing_;
    size_t queued_ = 0;
    uint32_t root_cursor_ = 0, roots_;
    size_t active_ = 0, capacity_;
    bool cancelled_ = false;
    uint64_t created_ = 0, split_ = 0, peak_ = 0, stolen_ = 0;
public:
    SearchTaskQueue(uint32_t roots, size_t workers, bool stealing = false)
        : local_(workers), stealing_(stealing), roots_(roots), capacity_(std::max<size_t>(8, workers * 8)) {}
    bool take(SearchTask& task, uint32_t worker = 0) {
        std::unique_lock<std::mutex> lock(mutex_);
        ready_.wait(lock, [&] { return cancelled_ || queued_ || root_cursor_ < roots_ || active_ == 0; });
        if (cancelled_) return false;
        if (queued_) {
            if (!stealing_) {
                task = std::move(queue_.front()); queue_.pop_front();
            } else if (!local_[worker].empty()) {
                task = std::move(local_[worker].back()); local_[worker].pop_back();
            } else {
                for (size_t step = 1; step < local_.size(); ++step) {
                    auto& victim = local_[(worker + step) % local_.size()];
                    if (victim.empty()) continue;
                    task = std::move(victim.front()); victim.pop_front();
                    ++stolen_; break;
                }
            }
            --queued_;
        } else if (root_cursor_ < roots_) {
            task.prefix.clear();
            task.begin = root_cursor_;
            task.end = root_cursor_ + std::min<uint32_t>(32, roots_ - root_cursor_);
            root_cursor_ = task.end;
            ++created_;
        } else {
            return false; // no roots, queued tasks, or in-flight producers remain
        }
        ++active_;
        return true;
    }
    void finish() {
        std::lock_guard<std::mutex> lock(mutex_);
        --active_;
        ready_.notify_all();
    }
    bool donate(const std::vector<Vertex>& embedding, uint32_t depth,
                uint32_t next, uint32_t& end, uint32_t threshold, uint32_t worker = 0) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (cancelled_ || queued_ >= capacity_ || end - next < std::max<uint32_t>(2, threshold)) return false;
        uint32_t middle = next + (end - next) / 2;
        SearchTask task;
        task.prefix.assign(embedding.begin() + 1, embedding.begin() + depth);
        task.begin = middle;
        task.end = end;
        if (stealing_) local_[worker].push_back(std::move(task));
        else queue_.push_back(std::move(task));
        ++queued_;
        end = middle; // The donor keeps the disjoint lower half.
        ++created_;
        ++split_;
        peak_ = std::max<uint64_t>(peak_, queued_);
        ready_.notify_one();
        return true;
    }
    void cancel() {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelled_ = true;
        ready_.notify_all();
    }
    uint64_t created() const { return created_; } // read only after all workers join
    uint64_t splits() const { return split_; }
    uint64_t peak() const { return peak_; }
    uint64_t stolen() const { return stolen_; }
};
