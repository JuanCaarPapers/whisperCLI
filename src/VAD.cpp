#include "VAD.hpp"
#include <cmath>
#include <algorithm>

VAD::VAD() : cfg_({}) {}
VAD::VAD(Config cfg) : cfg_(cfg) {}

bool VAD::process(const float* samples, int n_samples) {
    float rms = computeRMS(samples, n_samples);

    if (rms >= cfg_.rms_threshold) {
        // Active speech — accumulate
        speech_buf_.insert(speech_buf_.end(), samples, samples + n_samples);
        // Reset hangover counter
        int samples_per_ms = cfg_.sample_rate / 1000;
        hangover_frames_remaining_ = cfg_.hangover_ms * samples_per_ms / n_samples;
        triggered_ = true;
    } else if (triggered_ && hangover_frames_remaining_ > 0) {
        // Hangover — keep buffering a bit past end of speech
        speech_buf_.insert(speech_buf_.end(), samples, samples + n_samples);
        --hangover_frames_remaining_;
    } else if (triggered_) {
        // Hangover expired — flush
        triggered_ = false;
        return true;
    }
    // If we have accumulated a lot of speech (> 10s), flush anyway
    // to prevent the buffer from growing without bound
    int max_samples = cfg_.sample_rate * 10;
    if (triggered_ && static_cast<int>(speech_buf_.size()) > max_samples) {
        return true;
    }

    return false;
}

void VAD::drainBuffer(std::vector<float>& out) {
    out = std::move(speech_buf_);
    speech_buf_.clear();
    hangover_frames_remaining_ = 0;
    triggered_ = false;
}

float VAD::computeRMS(const float* s, int n) const {
    if (n == 0) return 0.f;
    double acc = 0.0;
    for (int i = 0; i < n; ++i) {
        acc += static_cast<double>(s[i]) * s[i];
    }
    return static_cast<float>(std::sqrt(acc / n));
}
