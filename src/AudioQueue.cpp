#include "AudioQueue.hpp"

void AudioQueue::push(std::vector<float> chunk) {
    std::unique_lock<std::mutex> lock(mutex_);
    // Drop oldest chunk if buffer is full (transcriber is falling behind)
    if (static_cast<int>(queue_.size()) >= kMaxChunks) {
        queue_.pop_front();
    }
    queue_.push_back(std::move(chunk));
    cv_.notify_one();
}

std::optional<std::vector<float>> AudioQueue::pop(const std::atomic<bool>& quit) {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this, &quit] {
        return !queue_.empty() || shutdown_ || quit.load(std::memory_order_relaxed);
    });

    if (queue_.empty()) {
        return std::nullopt;
    }

    auto chunk = std::move(queue_.front());
    queue_.pop_front();
    return chunk;
}

void AudioQueue::shutdown() {
    std::unique_lock<std::mutex> lock(mutex_);
    shutdown_ = true;
    cv_.notify_all();
}

void AudioQueue::reset() {
    std::unique_lock<std::mutex> lock(mutex_);
    queue_.clear();
    shutdown_ = false;
}
