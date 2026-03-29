#include "Transcriber.hpp"
#include "AudioQueue.hpp"
#include "TranscriptStore.hpp"

#include "whisper.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

// WHISPER_SAMPLE_RATE is defined in whisper.h as 16000
static constexpr int kSampleRate = 16000;

Transcriber::Transcriber(Config cfg,
                         AudioQueue& queue,
                         TranscriptStore& store,
                         std::function<void()> on_new_segment)
    : cfg_(std::move(cfg))
    , queue_(queue)
    , store_(store)
    , on_new_segment_(std::move(on_new_segment)) {}

Transcriber::~Transcriber() {
    stop();
    if (ctx_) {
        whisper_free(ctx_);
        ctx_ = nullptr;
    }
}

bool Transcriber::init() {
    whisper_context_params cparams = whisper_context_default_params();
    cparams.use_gpu    = cfg_.use_gpu;
    cparams.flash_attn = cfg_.flash_attn;

    ctx_ = whisper_init_from_file_with_params(cfg_.model_path.c_str(), cparams);
    if (!ctx_) {
        last_error_ = "Failed to load model: " + cfg_.model_path;
        return false;
    }
    return true;
}

void Transcriber::start() {
    quit_.store(false);
    worker_ = std::thread(&Transcriber::run, this);
}

void Transcriber::stop() {
    quit_.store(true);
    queue_.shutdown();
    if (worker_.joinable()) {
        worker_.join();
    }
}

// ─── Worker loop ─────────────────────────────────────────────────────────────

void Transcriber::run() {
    const int n_keep = (cfg_.keep_ms * kSampleRate) / 1000; // overlap samples

    while (!quit_.load(std::memory_order_relaxed)) {
        auto chunk_opt = queue_.pop(quit_);
        if (!chunk_opt) break;

        // Build the audio window: overlap_buf_ + new chunk
        std::vector<float> audio;
        audio.reserve(overlap_buf_.size() + chunk_opt->size());
        audio.insert(audio.end(), overlap_buf_.begin(), overlap_buf_.end());
        audio.insert(audio.end(), chunk_opt->begin(), chunk_opt->end());

        // Require at least 250 ms of audio to avoid empty-segment hallucinations
        if (static_cast<int>(audio.size()) < kSampleRate / 4) continue;

        fprintf(stderr, "[Transcriber] chunk %.0f ms → whisper\n",
                audio.size() * 1000.0 / kSampleRate);

        // ── whisper_full_params tuned for real-time ──────────────────────────
        whisper_full_params wparams =
            whisper_full_default_params(WHISPER_SAMPLING_GREEDY);

        wparams.n_threads        = cfg_.n_threads;
        wparams.single_segment   = true;   // one output segment → lower latency
        wparams.no_timestamps    = true;   // skip timestamp decoding for speed
        wparams.print_special    = false;
        wparams.print_progress   = false;
        wparams.print_realtime   = false;
        wparams.print_timestamps = false;
        wparams.no_context       = true;   // don't prepend prior text as prompt
        wparams.suppress_blank   = true;
        wparams.suppress_nst     = true;
        wparams.temperature      = 0.0f;   // greedy — no sampling randomness
        wparams.temperature_inc  = 0.2f;   // allow fallback if output looks wrong
        // Permissive thresholds — previous values (0.3 / 2.4 / -1.0) were
        // over-filtering real speech. Use defaults from whisper_full_default_params
        // except no_speech_thold which we raise slightly to still suppress silence.
        wparams.no_speech_thold  = 0.9f;   // only suppress when very confident no speech
        wparams.entropy_thold    = 100.0f; // disable entropy filtering
        wparams.logprob_thold    = -100.0f; // disable logprob filtering (was -1.0, over-filtered)
        wparams.max_tokens       = 64;

        // Language / auto-detect
        // NOTE: detect_language=true causes whisper to return 0 immediately after
        // language detection without transcribing (see whisper.cpp line ~6815).
        // Use language=nullptr instead: it triggers the same auto-detect path but
        // continues into transcription.
        if (cfg_.language.empty() || cfg_.language == "auto") {
            wparams.language        = nullptr;  // triggers auto-detect + transcription
            wparams.detect_language = false;
        } else {
            wparams.language        = cfg_.language.c_str();
            wparams.detect_language = false;
        }

        // Disable built-in VAD (we do our own energy-based gating)
        wparams.vad = false;

        int wret = whisper_full(ctx_, wparams, audio.data(),
                                static_cast<int>(audio.size()));
        fprintf(stderr, "[Transcriber] whisper_full returned %d, segments: %d\n",
                wret, wret == 0 ? whisper_full_n_segments(ctx_) : -1);
        if (wret == 0) {
            extractAndStore(ctx_);
        } else {
            fprintf(stderr, "[Transcriber] whisper_full ERROR\n");
        }

        // Save tail as overlap for next chunk
        if (static_cast<int>(audio.size()) > n_keep) {
            overlap_buf_.assign(audio.end() - n_keep, audio.end());
        } else {
            overlap_buf_ = audio;
        }
    }
}

void Transcriber::extractAndStore(whisper_context* ctx) {
    int n_seg = whisper_full_n_segments(ctx);
    for (int i = 0; i < n_seg; ++i) {
        const char* text = whisper_full_get_segment_text(ctx, i);
        fprintf(stderr, "[Transcriber] seg[%d] raw: '%s'\n", i, text ? text : "(null)");
        if (!text || text[0] == '\0') continue;

        std::string line(text);

        // Trim leading/trailing whitespace
        auto not_space = [](unsigned char c) { return !std::isspace(c); };
        line.erase(line.begin(),
                   std::find_if(line.begin(), line.end(), not_space));
        line.erase(std::find_if(line.rbegin(), line.rend(), not_space).base(),
                   line.end());

        if (line.empty()) continue;

        store_.appendLine(line);
        if (on_new_segment_) on_new_segment_();
    }
}
