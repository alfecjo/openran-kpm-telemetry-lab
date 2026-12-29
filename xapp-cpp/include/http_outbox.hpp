#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

namespace xapp {

struct HttpOutboxItem {
  std::string url;
  std::string tag;
  std::string json_payload;
};

class BoundedHttpQueue {
public:
  void init(size_t max_capacity) {
    std::lock_guard<std::mutex> lock(mtx_);
    max_capacity_ = max_capacity > 0 ? max_capacity : 1000;
    stop_ = false;
  }

  void push(HttpOutboxItem &&item) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (queue_.size() >= max_capacity_) {
      queue_.pop_front();
      dropped_count_.fetch_add(1, std::memory_order_relaxed);
    }
    queue_.push_back(std::move(item));
    cv_.notify_one();
  }

  bool pop(HttpOutboxItem &out) {
    std::unique_lock<std::mutex> lock(mtx_);
    cv_.wait(lock, [this] { return !queue_.empty() || stop_; });
    if (stop_ && queue_.empty()) {
      return false;
    }
    out = std::move(queue_.front());
    queue_.pop_front();
    return true;
  }

  void shutdown() {
    std::lock_guard<std::mutex> lock(mtx_);
    stop_ = true;
    cv_.notify_all();
  }

  uint64_t dropped_count() const {
    return dropped_count_.load(std::memory_order_relaxed);
  }

private:
  size_t max_capacity_{1000};
  std::deque<HttpOutboxItem> queue_;
  mutable std::mutex mtx_;
  std::condition_variable cv_;
  bool stop_{false};
  std::atomic<uint64_t> dropped_count_{0};
};

inline BoundedHttpQueue g_http_queue;

} // namespace xapp
