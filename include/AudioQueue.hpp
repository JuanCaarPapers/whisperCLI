#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <vector>

/// Thread-safe bounded queue of audio chunks.
/// Producer: AudioCapture callback (real-time audio thread).
/// Consumer: Transcriber worker thread.
class AudioQueue {
public:
    static constexpr int kMaxChunks = 8;

    void push(std::vector<float> chunk);

    /// Blocks until a chunk is available or shutdown is signalled.
    /// Returns nullopt on shutdown.
    std::optional<std::vector<float>> pop(const std::atomic<bool>& quit);

    void shutdown();
    void reset();    // clear shutdown flag and drain queue for re-use

private:
    std::mutex              mutex_;
    std::condition_variable cv_;
    std::deque<std::vector<float>> queue_;
    bool shutdown_ = false;
};
