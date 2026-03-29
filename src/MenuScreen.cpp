#include "MenuScreen.hpp"

#include <ftxui/component/app.hpp>
#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/color.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace ftxui;

// ─── Model catalogue ──────────────────────────────────────────────────────────

struct ModelInfo {
    std::string name;       // whisper name, e.g. "small"
    std::string filename;   // bin file, e.g. "ggml-small.bin"
    std::string size_str;   // human-readable size
};

static const std::vector<ModelInfo> kModels = {
    { "tiny",     "ggml-tiny.bin",     "~75 MB"  },
    { "base",     "ggml-base.bin",     "~148 MB" },
    { "small",    "ggml-small.bin",    "~488 MB" },
    { "medium",   "ggml-medium.bin",   "~1.5 GB" },
    { "large-v2", "ggml-large-v2.bin", "~3.1 GB" },
};

// ─── Language catalogue ───────────────────────────────────────────────────────

struct LangInfo { std::string code; std::string label; };

static const std::vector<LangInfo> kLangs = {
    { "auto", "Auto-detect" },
    { "es",   "Español"     },
    { "en",   "English"     },
    { "fr",   "Français"    },
    { "de",   "Deutsch"     },
    { "it",   "Italiano"    },
    { "pt",   "Português"   },
    { "zh",   "中文"         },
    { "ja",   "日本語"       },
    { "ko",   "한국어"       },
    { "ru",   "Русский"     },
    { "ar",   "العربية"     },
};

// ─── Helpers ──────────────────────────────────────────────────────────────────

static bool modelInstalled(const std::string& filename) {
    std::ifstream f("models/" + filename);
    return f.good();
}

static std::string modelPath(const std::string& filename) {
    return "models/" + filename;
}

// Download spinner frames
static const char* kSpinner[] = { "⠋","⠙","⠹","⠸","⠼","⠴","⠦","⠧","⠇","⠏" };
static int kSpinnerLen = 10;

// ─── MenuScreen::run ──────────────────────────────────────────────────────────

MenuScreen::Result MenuScreen::run() {
    auto app = App::FullscreenAlternateScreen();

    // ── State ─────────────────────────────────────────────────────────────────
    int  model_idx = 2;   // default: small
    int  lang_idx  = 0;   // default: auto
    bool on_models = true; // focus: true=model list, false=language list

    // Download state per model
    enum class DlState { Idle, Downloading, Done, Error };
    std::vector<std::atomic<DlState>> dl_state(kModels.size());
    for (auto& s : dl_state) s.store(DlState::Idle);
    std::vector<std::thread> dl_threads(kModels.size());

    std::atomic<int> spinner_frame{0};

    Result result;

    // ── Spinner timer ─────────────────────────────────────────────────────────
    std::atomic<bool> timer_active{true};
    std::thread timer([&] {
        while (timer_active.load(std::memory_order_relaxed)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            spinner_frame.fetch_add(1, std::memory_order_relaxed);
            app.Post(Closure([]{}));
        }
    });

    // ── FTXUI component ───────────────────────────────────────────────────────
    auto root = Renderer([&] {
        // ── Header ────────────────────────────────────────────────────────────
        auto header = hbox({
            text(" WhisperCLI ") | bold | color(Color::Cyan) | inverted,
            filler(),
            text(" v2 ") | dim,
        });

        // ── Model list ────────────────────────────────────────────────────────
        Elements model_rows;
        int sf = spinner_frame.load() % kSpinnerLen;
        for (int i = 0; i < (int)kModels.size(); ++i) {
            const auto& m  = kModels[i];
            DlState     ds = dl_state[i].load();
            bool installed = (ds == DlState::Done) || modelInstalled(m.filename);

            // Status indicator
            Element status_elem;
            if (ds == DlState::Downloading) {
                status_elem = hbox({
                    text(kSpinner[sf]) | color(Color::Yellow),
                    text(" descargando...") | color(Color::Yellow),
                });
            } else if (ds == DlState::Error) {
                status_elem = text("✗ error") | color(Color::Red);
            } else if (installed) {
                status_elem = text("✓ instalado") | color(Color::Green);
            } else {
                status_elem = text("  no instalado") | dim;
            }

            bool selected = (i == model_idx);
            auto name_col  = text((selected ? " ▶ " : "   ") + m.name) | (selected ? bold : dim);
            auto size_col  = text(m.size_str);
            auto row = hbox({
                name_col  | size(WIDTH, EQUAL, 16),
                size_col  | size(WIDTH, EQUAL, 10) | dim,
                status_elem,
            });

            if (selected && on_models)
                row = row | inverted;

            model_rows.push_back(row);
        }

        auto model_section = window(
            text(" Modelos ") | bold,
            vbox(std::move(model_rows))
        );

        // ── Model actions hint ─────────────────────────────────────────────────
        DlState cur_ds = dl_state[model_idx].load();
        bool cur_installed = (cur_ds == DlState::Done) || modelInstalled(kModels[model_idx].filename);

        auto actions = hbox({
            text("  "),
            text("[D]") | bold | color(Color::Cyan),
            text(" Descargar   "),
            text("[X]") | bold | color(Color::Red),
            text(" Borrar  "),
            text("(modelo seleccionado: ") | dim,
            text(kModels[model_idx].name) | bold,
            text(cur_installed ? " ✓)" : " — no instalado)") | dim,
        });

        // ── Language list ─────────────────────────────────────────────────────
        Elements lang_elems;
        for (int i = 0; i < (int)kLangs.size(); ++i) {
            bool sel = (i == lang_idx);
            auto row = hbox({
                text(sel ? " ▶ " : "   "),
                text(kLangs[i].code) | size(WIDTH, EQUAL, 6) | (sel ? bold : dim),
                text(kLangs[i].label) | dim,
            });
            if (sel && !on_models) row = row | inverted;
            lang_elems.push_back(row);
        }

        auto lang_section = window(
            text(" Idioma ") | bold,
            vbox(std::move(lang_elems))
        );

        // ── Bottom bar ────────────────────────────────────────────────────────
        auto bottom = hbox({
            text(" Tab") | bold | color(Color::Cyan),
            text("=cambiar sección  "),
            text("↑↓") | bold | color(Color::Cyan),
            text("=navegar  "),
            text("ENTER") | bold | color(Color::Green),
            text("=iniciar  "),
            text("Q") | bold | color(Color::Red),
            text("=salir"),
        }) | dim;

        // ── Layout ────────────────────────────────────────────────────────────
        return vbox({
            header,
            separator(),
            hbox({
                vbox({ model_section | flex, actions, text("") }) | flex,
                separator(),
                lang_section,
            }) | flex,
            separator(),
            bottom,
        });
    });

    root = CatchEvent(root, [&](Event event) -> bool {
        // ── Quit ──────────────────────────────────────────────────────────────
        if (event == Event::Character('q') || event == Event::Character('Q')) {
            result.quit = true;
            app.Exit();
            return true;
        }

        // ── Tab: switch section ───────────────────────────────────────────────
        if (event == Event::Tab || event == Event::TabReverse) {
            on_models = !on_models;
            return true;
        }

        // ── Navigation ────────────────────────────────────────────────────────
        if (event == Event::ArrowUp) {
            if (on_models)
                model_idx = std::max(0, model_idx - 1);
            else
                lang_idx = std::max(0, lang_idx - 1);
            return true;
        }
        if (event == Event::ArrowDown) {
            if (on_models)
                model_idx = std::min((int)kModels.size() - 1, model_idx + 1);
            else
                lang_idx = std::min((int)kLangs.size() - 1, lang_idx + 1);
            return true;
        }

        // ── Download ──────────────────────────────────────────────────────────
        if (event == Event::Character('d') || event == Event::Character('D')) {
            int idx = model_idx;
            DlState ds = dl_state[idx].load();
            if (ds == DlState::Idle || ds == DlState::Error) {
                if (!modelInstalled(kModels[idx].filename)) {
                    dl_state[idx].store(DlState::Downloading);
                    if (dl_threads[idx].joinable()) dl_threads[idx].join();
                    dl_threads[idx] = std::thread([&, idx] {
                        std::string cmd =
                            "bash extern/whisper.cpp/models/download-ggml-model.sh "
                            + kModels[idx].name + " models/ > /dev/null 2>&1";
                        int ret = std::system(cmd.c_str());
                        dl_state[idx].store(ret == 0 ? DlState::Done : DlState::Error);
                    });
                }
            }
            return true;
        }

        // ── Delete ────────────────────────────────────────────────────────────
        if (event == Event::Character('x') || event == Event::Character('X')) {
            int idx = model_idx;
            if (modelInstalled(kModels[idx].filename)) {
                std::remove(modelPath(kModels[idx].filename).c_str());
                dl_state[idx].store(DlState::Idle);
            }
            return true;
        }

        // ── Start transcription ───────────────────────────────────────────────
        if (event == Event::Return) {
            if (modelInstalled(kModels[model_idx].filename)) {
                result.quit       = false;
                result.model_path = modelPath(kModels[model_idx].filename);
                result.language   = kLangs[lang_idx].code;
                app.Exit();
            }
            return true;
        }

        return false;
    });

    app.Loop(root);

    // Cleanup: stop timer, join any running download threads
    timer_active.store(false);
    timer.join();
    for (auto& t : dl_threads) {
        if (t.joinable()) t.join();
    }

    return result;
}
