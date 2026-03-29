# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Build Commands

```bash
# Configure (from project root)
cmake -B build -DCMAKE_BUILD_TYPE=Release

# Build
cmake --build build -j$(sysctl -n hw.ncpu)

# Run
./build/whisperCLI [options]
```

**CLI options:**
- `-o <path>` — save transcript to file on exit
- `--no-gpu` — disable Metal (CPU-only)
- `-t <N>` — CPU threads for encoder (default 4)
- `--vad-threshold <F>` — RMS threshold for VAD (default 0.010)

No tests exist in this project.

## Architecture

**Data flow:** Microphone → `AudioCapture` → `VAD` → `AudioQueue` → `Transcriber` → `TranscriptStore` → `TUI`

**Threading model:**
| Thread | Owned By | Sync |
|--------|----------|------|
| miniaudio real-time callback (audio) | OS | `atomic<float>` RMS |
| FTXUI event loop + render (main) | `App` | FTXUI closures |
| Inference worker | `Transcriber` | `AudioQueue` condvar + `TranscriptStore` mutex |
| Model download (per model) | `App` | `atomic<DlState>` |

**Key components:**
- **`App`** — orchestrates Menu → Loading → Transcribing state machine; owns all component lifecycle; spawns model downloads via `bash extern/whisper.cpp/models/download-ggml-model.sh`
- **`AudioCapture`** — Pimpl wrapping miniaudio at 16kHz mono float32; exposes atomic RMS for VU meter; fires `DataCallback` on audio thread
- **`VAD`** — energy-based (RMS threshold); buffers speech with 250ms minimum and 400ms hangover; auto-flushes at 10s; drains to `AudioQueue`
- **`AudioQueue`** — bounded (8 chunks) thread-safe FIFO with `shutdown()` signal; drops oldest on overflow
- **`Transcriber`** — pops from `AudioQueue`, runs `whisper_full()` with 300ms overlap, stores results in `TranscriptStore`, fires `on_new_segment_` callback for TUI re-render
- **`TranscriptStore`** — mutex-protected `vector<string>`; read by TUI and file export
- **`TUI`** — FTXUI rendering at ~80ms refresh; scrollable transcript (20 lines); VU meter; pause/save overlay; `AppHandle` mutex guards `notify()` calls from Transcriber thread
- **`MenuScreen`** — model/language selection; D/X keys to download/delete models; spawns per-model download threads

## Build Quirks

- **Apple Clang OBJC/OBJCXX issue**: ggml-metal-device.m requires `-Wno-implicit-int-conversion` and explicit `void*` cast suppression — already handled in CMakeLists.txt via per-file compile flags
- **Architecture**: arm64 only (`-march=armv8-a+fp+simp`); Metal GPU via GGML backend (`GGML_METAL=ON`, `GGML_METAL_EMBED_LIBRARY=ON`)
- **miniaudio**: compiled as single translation unit with `-Wno-everything`; all warnings suppressed intentionally

## Dependencies (git submodules)

- `extern/whisper.cpp` — OpenAI Whisper C++ with GGML Metal backend
- `extern/ftxui` — terminal UI (Component + DOM + Screen)
- `extern/CLI11` — header-only CLI argument parsing
- `extern/miniaudio` — single-header audio capture
