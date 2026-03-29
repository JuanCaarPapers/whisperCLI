#include "AudioCapture.hpp"

#include <cmath>
#include <cstring>
#include <stdexcept>

// Pull in the full miniaudio types here (not in the header).
#include "miniaudio.h"

struct AudioCapture::Impl {
    ma_device device;
    bool      initialized = false;
};

AudioCapture::AudioCapture(DataCallback cb, int sample_rate)
    : impl_(new Impl()), cb_(std::move(cb)), sample_rate_(sample_rate) {}

AudioCapture::~AudioCapture() {
    stop();
    delete impl_;
}

bool AudioCapture::start() {
    if (impl_->initialized) return true;

    ma_device_config config = ma_device_config_init(ma_device_type_capture);
    config.capture.format   = ma_format_f32;
    config.capture.channels = 1;
    config.sampleRate       = static_cast<ma_uint32>(sample_rate_);
    config.dataCallback     = AudioCapture::maDataCallback;
    config.pUserData        = this;

    if (ma_device_init(nullptr, &config, &impl_->device) != MA_SUCCESS) {
        return false;
    }
    impl_->initialized = true;

    if (ma_device_start(&impl_->device) != MA_SUCCESS) {
        ma_device_uninit(&impl_->device);
        impl_->initialized = false;
        return false;
    }
    return true;
}

void AudioCapture::stop() {
    if (!impl_->initialized) return;
    ma_device_uninit(&impl_->device);
    impl_->initialized = false;
    rms_level_.store(0.f, std::memory_order_relaxed);
}

void AudioCapture::maDataCallback(ma_device* dev, void* /*out*/,
                                  const void* input, ma_uint32 frameCount) {
    auto* self = static_cast<AudioCapture*>(dev->pUserData);
    if (self->paused_.load(std::memory_order_relaxed)) {
        self->rms_level_.store(0.f, std::memory_order_relaxed);
        return;
    }

    const float* samples = static_cast<const float*>(input);

    // Update RMS level for the VU meter (atomic, no lock needed for display).
    double acc = 0.0;
    for (ma_uint32 i = 0; i < frameCount; ++i) {
        acc += static_cast<double>(samples[i]) * samples[i];
    }
    float rms = static_cast<float>(std::sqrt(acc / frameCount));
    self->rms_level_.store(rms, std::memory_order_relaxed);

    self->cb_(samples, frameCount);
}
