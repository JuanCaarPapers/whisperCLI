#include "TUI.hpp"
#include "AudioCapture.hpp"
#include "TranscriptStore.hpp"

#include <ftxui/component/app.hpp>
#include <ftxui/component/component.hpp>
#include <ftxui/component/component_options.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/color.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace ftxui;

// ─── AppHandle stores the App pointer behind a mutex ─────────────────────────
struct TUI::AppHandle {
    std::mutex  mutex;
    ftxui::App* app = nullptr;
};

// ─── Constructor / Destructor ─────────────────────────────────────────────────

TUI::TUI(Config cfg,
         TranscriptStore& store,
         AudioCapture& audio,
         std::atomic<bool>& is_paused,
         std::atomic<bool>& should_quit)
    : cfg_(std::move(cfg))
    , store_(store)
    , audio_(audio)
    , is_paused_(is_paused)
    , should_quit_(should_quit)
    , handle_(new AppHandle()) {}

// ─── Thread-safe notify ───────────────────────────────────────────────────────

void TUI::notify() {
    std::lock_guard<std::mutex> lock(handle_->mutex);
    if (handle_->app) {
        handle_->app->Post(Closure([]{}));
    }
}

// ─── Helpers ──────────────────────────────────────────────────────────────────

static void saveToFile(const std::string& path,
                       const std::vector<std::string>& lines) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return;
    for (const auto& line : lines) {
        std::fputs(line.c_str(), f);
        std::fputc('\n', f);
    }
    std::fclose(f);
}

// Build a simple block VU-meter bar from a level in [0, 1]
static Element vuMeter(float level) {
    float scaled = std::min(1.0f, level * 12.0f);
    int filled   = static_cast<int>(scaled * 38);
    filled       = std::max(0, std::min(38, filled));

    std::string bar(static_cast<size_t>(filled), '#');
    bar.resize(38, ' ');

    Color bar_color = (level > 0.06f) ? Color::Red :
                      (level > 0.02f) ? Color::GreenLight :
                                        Color::Green;

    return hbox({
        text(" MIC ") | dim,
        text("["),
        text(bar) | color(bar_color),
        text("]"),
        text(" "),
    });
}

// ─── Main TUI loop ────────────────────────────────────────────────────────────

void TUI::run() {
    auto app = App::FullscreenAlternateScreen();

    // Register app pointer so notify() and timer can Post() to it
    {
        std::lock_guard<std::mutex> lock(handle_->mutex);
        handle_->app = &app;
    }

    // ── State ─────────────────────────────────────────────────────────────────
    int  scroll_offset = 0;
    bool save_overlay  = false;
    std::string save_filename = "transcripcion.txt";
    std::string saved_hint;
    int  saved_hint_ttl = 0;

    // ── Save overlay input component ──────────────────────────────────────────
    InputOption input_opt;
    input_opt.multiline = false;
    auto filename_input = Input(&save_filename, "transcripcion.txt", input_opt);

    auto layout = Container::Vertical({filename_input});

    // ── Root component ────────────────────────────────────────────────────────
    auto root = Renderer(layout, [&] {
        // --- VU meter ---
        float level = audio_.rmsLevel();
        auto vu     = vuMeter(level);

        // --- Transcript ---
        auto lines = store_.snapshot();
        Elements elems;

        int total     = static_cast<int>(lines.size());
        int max_lines = 20;
        int start     = std::max(0, total - max_lines - scroll_offset);
        int end       = std::max(0, total - scroll_offset);

        if (lines.empty()) {
            elems.push_back(
                text(" Escuchando... habla para comenzar la transcripción.") | dim
            );
        } else {
            for (int i = start; i < end; ++i) {
                if (i == total - 1 && scroll_offset == 0) {
                    elems.push_back(text(" " + lines[i]) | bold);
                } else {
                    elems.push_back(text(" " + lines[i]) | dim);
                }
            }
        }

        auto transcript_box =
            window(
                hbox({ text(" Transcripción "),
                       text(std::to_string(total) + " líneas") | dim }),
                vbox(std::move(elems)) | yframe
            );

        // --- Status bar ---
        bool paused = is_paused_.load();
        std::string status_text  = paused ? " PAUSADO " : " GRABANDO ";
        Color status_color       = paused ? Color::Yellow : Color::Green;

        std::string hint = paused
            ? "  espacio=reanudar  q=salir  ↑↓=scroll"
            : "  espacio=pausar    q=salir  ↑↓=scroll";
        if (!saved_hint.empty()) hint += "  " + saved_hint;

        auto status = hbox({
            text(status_text) | bold | color(status_color) | inverted,
            text(hint) | dim,
            filler(),
            text(scroll_offset > 0
                ? " [SCROLL +" + std::to_string(scroll_offset) + "] "
                : "") | color(Color::Yellow),
        });

        // TTL for saved hint
        if (saved_hint_ttl > 0) --saved_hint_ttl;
        if (saved_hint_ttl == 0) saved_hint.clear();

        auto main_ui = vbox({
            vu,
            separator(),
            transcript_box | flex,
            separator(),
            status,
        });

        // --- Save overlay (shown when paused) ---
        if (save_overlay) {
            auto overlay = window(
                text(" Guardar transcripción ") | bold,
                vbox({
                    text(""),
                    hbox({ text("  Archivo: "), filename_input->Render() | flex }) | border,
                    text(""),
                    hbox({
                        text("  ") ,
                        text("ENTER") | bold | color(Color::Green),
                        text(" = Guardar      "),
                        text("ESC") | bold | color(Color::Yellow),
                        text(" = Reanudar sin guardar"),
                    }) | dim,
                    text(""),
                })
            ) | center;
            return dbox({ main_ui, overlay });
        }

        return main_ui;
    });

    root = CatchEvent(root, [&](Event event) -> bool {
        // ── Quit ──────────────────────────────────────────────────────────────
        if (!save_overlay &&
            (event == Event::Character('q') || event == Event::Character('Q'))) {
            {
                std::lock_guard<std::mutex> lock(handle_->mutex);
                handle_->app = nullptr;
            }
            should_quit_.store(true);
            app.Exit();
            return true;
        }

        // ── Overlay: confirm save ─────────────────────────────────────────────
        if (save_overlay && event == Event::Return) {
            if (!save_filename.empty()) {
                saveToFile(save_filename, store_.snapshot());
                saved_hint     = "[guardado en " + save_filename + "]";
                saved_hint_ttl = 60;
            }
            save_overlay = false;
            is_paused_.store(false);
            audio_.setPaused(false);
            return true;
        }

        // ── Overlay: cancel ───────────────────────────────────────────────────
        if (save_overlay && event == Event::Escape) {
            save_overlay = false;
            is_paused_.store(false);
            audio_.setPaused(false);
            return true;
        }

        // ── Let overlay input consume other keys ──────────────────────────────
        if (save_overlay) {
            return false; // delegate to filename_input
        }

        // ── Space: pause → show save overlay ─────────────────────────────────
        if (event == Event::Character(' ')) {
            bool paused = is_paused_.load();
            if (!paused) {
                is_paused_.store(true);
                audio_.setPaused(true);
                save_overlay = true;
            } else {
                // Already paused (e.g. from menu): just unpause
                is_paused_.store(false);
                audio_.setPaused(false);
            }
            return true;
        }

        // ── Scroll ────────────────────────────────────────────────────────────
        if (event == Event::ArrowUp) {
            ++scroll_offset;
            return true;
        }
        if (event == Event::ArrowDown) {
            scroll_offset = std::max(0, scroll_offset - 1);
            return true;
        }
        if (event == Event::Home) {
            scroll_offset = 0;
            return true;
        }

        return false;
    });

    // ── Continuous refresh timer (~80ms) for VU meter ─────────────────────────
    std::atomic<bool> timer_active{true};
    std::thread refresh_timer([&] {
        while (timer_active.load(std::memory_order_relaxed)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
            std::lock_guard<std::mutex> lock(handle_->mutex);
            if (handle_->app) handle_->app->Post(Closure([]{}));
        }
    });

    app.Loop(root);

    // Stop timer
    timer_active.store(false);
    refresh_timer.join();

    // On exit: if --output was set, save final transcript
    if (!cfg_.output_path.empty()) {
        saveToFile(cfg_.output_path, store_.snapshot());
    }

    // Clear handle
    {
        std::lock_guard<std::mutex> lock(handle_->mutex);
        handle_->app = nullptr;
    }

    delete handle_;
    handle_ = nullptr;
}
