#pragma once
#include <atomic>
#include <functional>

// Forward-declare ma_device to avoid pulling all of miniaudio.h into every TU.
struct ma_device;

/// Wraps a miniaudio capture device.
/// The DataCallback is called on the real-time audio thread.
class AudioCapture {
public:
    using DataCallback = std::function<void(const float* samples, uint32_t frameCount)>;

    explicit AudioCapture(DataCallback cb, int sample_rate = 16000);
    ~AudioCapture();

    // Non-copyable
    AudioCapture(const AudioCapture&) = delete;
    AudioCapture& operator=(const AudioCapture&) = delete;

    bool start();
    void stop();

    void setPaused(bool paused) { paused_.store(paused, std::memory_order_relaxed); }
    bool isPaused() const       { return paused_.load(std::memory_order_relaxed); }

    /// Current RMS level [0, 1]. Updated atomically from the audio thread.
    float rmsLevel() const { return rms_level_.load(std::memory_order_relaxed); }

private:
    static void maDataCallback(ma_device* dev, void* out, const void* in, uint32_t frames);

    struct Impl;
    Impl*          impl_;
    DataCallback   cb_;
    int            sample_rate_;
    std::atomic<float> rms_level_{0.f};
    std::atomic<bool>  paused_{false};
};
