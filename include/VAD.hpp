#pragma once
#include <vector>

/// Simple energy-based Voice Activity Detector.
/// Accumulates audio when RMS energy is above threshold,
/// returns true once minimum speech duration is met and silence begins.
class VAD {
public:
    struct Config {
        float rms_threshold  = 0.010f;  // ~-40 dB FS — rejects background noise
        int   sample_rate    = 16000;
        int   min_speech_ms  = 250;     // minimum speech before triggering
        int   hangover_ms    = 400;     // keep-alive after energy drops
    };

    VAD();
    explicit VAD(Config cfg);

    /// Feed a chunk of float32 mono samples.
    /// Returns true when buffered speech should be flushed for transcription.
    bool process(const float* samples, int n_samples);

    /// Drain the accumulated speech buffer into `out` and reset state.
    void drainBuffer(std::vector<float>& out);

    /// True while energy is above threshold (with hangover).
    bool isSpeech() const { return triggered_; }

private:
    float computeRMS(const float* s, int n) const;

    Config cfg_;
    std::vector<float> speech_buf_;
    int hangover_frames_remaining_ = 0;
    bool triggered_ = false;
};
