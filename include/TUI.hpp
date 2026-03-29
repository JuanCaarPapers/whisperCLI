#pragma once
#include <atomic>
#include <string>

class TranscriptStore;
class AudioCapture;

/// Builds the FTXUI component tree and runs the event loop.
/// Blocks until the user quits. Call notify() from any thread to trigger
/// a re-render after new transcript data arrives.
class TUI {
public:
    struct Config {
        std::string output_path; // empty = no save
    };

    TUI(Config cfg,
        TranscriptStore& store,
        AudioCapture& audio,
        std::atomic<bool>& is_paused,
        std::atomic<bool>& should_quit);

    /// Thread-safe: trigger a re-render from the Transcriber worker thread.
    /// Safe to call before run() — events are queued.
    void notify();

    /// Run the FTXUI event loop. Blocks until the user quits.
    void run();

private:
    Config            cfg_;
    TranscriptStore&  store_;
    AudioCapture&     audio_;
    std::atomic<bool>& is_paused_;
    std::atomic<bool>& should_quit_;

    // App pointer — set inside run(), used by notify().
    // Protected by the fact that notify() is only called from Transcriber
    // which starts after run() enters its loop.
    struct AppHandle;
    AppHandle* handle_ = nullptr;
};
