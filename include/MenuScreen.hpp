#pragma once
#include <atomic>
#include <string>

/// Initial menu screen: model selection, language selection, download/delete.
/// Blocks until the user starts transcription or quits.
class MenuScreen {
public:
    struct Result {
        bool        quit       = false;
        std::string model_path;   // e.g. "models/ggml-small.bin"
        std::string language;     // e.g. "auto", "es", "en"
    };

    /// Run the FTXUI menu loop. Returns the user's selection.
    Result run();
};
