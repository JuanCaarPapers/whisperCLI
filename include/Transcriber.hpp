#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

struct whisper_context;
class AudioQueue;
class TranscriptStore;

/// Runs faster-whisper inference in a dedicated daemon thread.
/// Consumes chunks from AudioQueue, posts results to TranscriptStore,
/// and fires on_new_segment so the TUI can trigger a re-render.
class Transcriber {
public:
    struct Config {
        std::string model_path;
        std::string language   = "auto"; // "auto" or "" → auto-detect
        bool        use_gpu    = true;
        bool        flash_attn = false;
        int         n_threads  = 4;
        int         keep_ms    = 300;    // overlap from previous chunk (samples)
    };

    Transcriber(Config cfg,
                AudioQueue& queue,
                TranscriptStore& store,
                std::function<void()> on_new_segment);
    ~Transcriber();

    /// Load model. Returns false on error — check lastError().
    bool init();

    /// Spawn the worker thread.
    void start();

    /// Signal stop and join the thread (blocks).
    void stop();

    std::string lastError() const { return last_error_; }

private:
    void run();
    void extractAndStore(whisper_context* ctx);

    Config            cfg_;
    AudioQueue&       queue_;
    TranscriptStore&  store_;
    std::function<void()> on_new_segment_;

    whisper_context*  ctx_ = nullptr;

    std::vector<float> overlap_buf_;   // tail of previous chunk

    std::thread       worker_;
    std::atomic<bool> quit_{false};
    std::string       last_error_;
};
