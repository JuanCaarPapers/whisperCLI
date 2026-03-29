#include "TranscriptStore.hpp"

void TranscriptStore::appendLine(const std::string& line) {
    std::unique_lock<std::mutex> lock(mutex_);
    lines_.push_back(line);
}

void TranscriptStore::clear() {
    std::unique_lock<std::mutex> lock(mutex_);
    lines_.clear();
}

std::vector<std::string> TranscriptStore::snapshot() const {
    std::unique_lock<std::mutex> lock(mutex_);
    return lines_;
}

int TranscriptStore::lineCount() const {
    std::unique_lock<std::mutex> lock(mutex_);
    return static_cast<int>(lines_.size());
}
