#pragma once
#include <string>

/// Full application controller: menu + loading + transcription in one FTXUI App.
/// Using a single App::Loop() avoids terminal-state corruption from multiple
/// FullscreenAlternateScreen instances in the same process.
class WhisperApp {
public:
    struct Config {
        float       vad_threshold = 0.005f;
        bool        use_gpu       = true;
        int         n_threads     = 4;
        std::string output_path;
    };

    explicit WhisperApp(Config cfg);
    void run(); // blocks until quit
private:
    Config cfg_;
};
