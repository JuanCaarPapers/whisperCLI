#pragma once
#include <mutex>
#include <string>
#include <vector>

/// Shared transcript state. Written by Transcriber, read by TUI.
class TranscriptStore {
public:
    void appendLine(const std::string& line);
    void clear();

    /// Returns a copy of all lines (under lock).
    std::vector<std::string> snapshot() const;

    int lineCount() const;

private:
    mutable std::mutex       mutex_;
    std::vector<std::string> lines_;
};
