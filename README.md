![whisperCLI Header](whisper_cli_header_1774787120216.png)

# 🎙️ whisperCLI

**whisperCLI** is a high-performance, real-time transcription tool for macOS. It leverages the power of OpenAI's Whisper models, optimized for Apple Silicon using **Metal GPU acceleration**, to provide a seamless speech-to-text experience directly in your terminal.

Whether you're taking notes during a meeting or transcribing recorded audio on the fly, whisperCLI delivers speed and accuracy with a modern, responsive TUI (Terminal User Interface).

---

## ✨ Features

- **🚀 Metal-Powered:** Fully optimized for M1/M2/M3 chips via the GGML Metal backend for lightning-fast inference.
- **🎧 Real-time Capture:** Low-latency microphone audio capture using `miniaudio`.
- **🗣️ VAD (Voice Activity Detection):** Smart energy-based detection to automatically segment and process speech.
- **🖥️ Modern TUI:** Interactive TUI built with `FTXUI`, featuring VU meters, scrollable transcripts, and easy model management.
- **📥 Model Management:** Built-in downloader for all Whisper GGML models (Tiny to Large).
- **💾 Export Support:** Save your transcripts to files automatically on exit.

---

## 🛠️ Installation & Build

### Prerequisites

- macOS (arm64 architecture recommended).
- `cmake` (version 3.21+).
- `git` (to manage submodules).

### Steps

1. **Clone the repository with submodules:**
   ```bash
   git clone --recursive https://github.com/yourusername/whisperCLI.git
   cd whisperCLI
   ```

2. **Configure with CMake:**
   ```bash
   cmake -B build -DCMAKE_BUILD_TYPE=Release
   ```

3. **Build the project:**
   ```bash
   cmake --build build -j$(sysctl -n hw.ncpu)
   ```

---

## 🚀 Usage

Once built, you can run the executable from the `build` directory:

```bash
./build/whisperCLI [options]
```

### Options

| Option | Description |
| :--- | :--- |
| `-o <path>` | Save transcript to the specified file on exit. |
| `--no-gpu` | Disable Metal acceleration and run on CPU only. |
| `-t <N>` | Number of CPU threads for the encoder (default: 4). |
| `--vad-threshold <F>` | RMS energy threshold for VAD (default: 0.010). |

### Keyboard Shortcuts (in Menu)
- `Enter`: Start transcription with the selected model.
- `D`: Download the selected model if missing.
- `X`: Delete the selected model to free up space.

---

## 🏗️ Architecture

The project is built on a robust multi-threaded pipeline:

1. **AudioCapture:** Collects 16kHz mono float32 audio via `miniaudio`.
2. **VAD:** Segments audio based on energy levels.
3. **AudioQueue:** A thread-safe FIFO that bridges audio capture and transcription.
4. **Transcriber:** Runs the Whisper model using `whisper.cpp`.
5. **TUI:** A high-speed UI loop using `FTXUI` providing real-time feedback and visualization.

---

## 🧱 Dependencies

This project is made possible by these incredible open-source projects:

- [whisper.cpp](https://github.com/ggerganov/whisper.cpp) — OpenAI Whisper implementation in C/C++.
- [ftxui](https://github.com/ArthurSonzogni/FTXUI) — Functional Terminal User Interface library.
- [CLI11](https://github.com/CLIUtils/CLI11) — Command line parser for C++.
- [miniaudio](https://github.com/mackron/miniaudio) — Single-header audio playback and capture library.

---

## 📜 License

This project is licensed under the MIT License - see the [LICENSE](LICENSE) file for details.
