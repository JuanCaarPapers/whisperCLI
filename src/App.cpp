#include "App.hpp"

#include "AudioCapture.hpp"
#include "AudioQueue.hpp"
#include "TranscriptStore.hpp"
#include "Transcriber.hpp"
#include "VAD.hpp"

#include <ftxui/component/app.hpp>
#include <ftxui/component/component.hpp>
#include <ftxui/component/component_options.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/color.hpp>
#include <ftxui/screen/terminal.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace ftxui;

// ─── Model catalogue ──────────────────────────────────────────────────────────

struct ModelInfo {
    std::string name;
    std::string filename;
    std::string size_str;
};

static const std::vector<ModelInfo> kModels = {
    { "tiny",     "ggml-tiny.bin",     "~75 MB"  },
    { "base",     "ggml-base.bin",     "~148 MB" },
    { "small",    "ggml-small.bin",    "~488 MB" },
    { "medium",   "ggml-medium.bin",   "~1.5 GB" },
    { "large-v2", "ggml-large-v2.bin", "~3.1 GB" },
};

static const std::vector<std::pair<std::string,std::string>> kLangs = {
    {"auto","Auto-detect"}, {"es","Español"},   {"en","English"},
    {"fr","Français"},      {"de","Deutsch"},    {"it","Italiano"},
    {"pt","Português"},     {"zh","中文"},        {"ja","日本語"},
    {"ko","한국어"},          {"ru","Русский"},    {"ar","العربية"},
};

static bool modelInstalled(const std::string& filename) {
    return std::ifstream("models/" + filename).good();
}

static const char* kSpinner[] = {"⠋","⠙","⠹","⠸","⠼","⠴","⠦","⠧","⠇","⠏"};

// ─── Helpers ──────────────────────────────────────────────────────────────────

static void saveToFile(const std::string& path,
                       const std::vector<std::string>& lines) {
    // Ensure parent directory exists
    try {
        auto dir = std::filesystem::path(path).parent_path();
        if (!dir.empty()) std::filesystem::create_directories(dir);
    } catch (...) {}

    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return;
    for (const auto& line : lines) { std::fputs(line.c_str(), f); std::fputc('\n', f); }
    std::fclose(f);
}

static std::string makeTimestampFilename(const std::string& dir) {
    auto now   = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    struct tm tm_info{};
    localtime_r(&t, &tm_info);
    char buf[32];
    std::strftime(buf, sizeof(buf), "grabacion-%Y%m%d-%H%M%S.txt", &tm_info);
    return dir + "/" + buf;
}

static Element vuMeter(float level) {
    float scaled = std::min(1.0f, level * 12.0f);
    int filled   = std::max(0, std::min(38, (int)(scaled * 38)));
    std::string bar(filled, '#');
    bar.resize(38, ' ');
    Color c = (level > 0.06f) ? Color::Red :
              (level > 0.02f) ? Color::GreenLight : Color::Green;
    return hbox({ text(" MIC ") | dim, text("["),
                  text(bar) | color(c), text("]"), text(" ") });
}

// ─── WhisperApp ───────────────────────────────────────────────────────────────

WhisperApp::WhisperApp(Config cfg) : cfg_(std::move(cfg)) {}

void WhisperApp::run() {
    auto app = App::FullscreenAlternateScreen();

    // ── Application state ─────────────────────────────────────────────────────
    enum class State { Menu, Loading, Transcribing };
    std::atomic<State> state{State::Menu};

    // ── Menu state ────────────────────────────────────────────────────────────
    int  model_idx  = 2;   // default: small
    int  lang_idx   = 0;   // default: auto
    bool on_models  = true;
    std::string menu_error;

    // Save destination folder (editable in menu)
    std::string save_dir     = "grabaciones";
    std::string temp_save_dir = save_dir;
    bool folder_overlay = false;   // "edit folder" overlay in menu

    enum class DlState { Idle, Downloading, Done, Error };
    std::vector<std::atomic<DlState>> dl_state(kModels.size());
    for (auto& s : dl_state) s.store(DlState::Idle);
    std::vector<std::thread> dl_threads(kModels.size());

    // ── Loading state ─────────────────────────────────────────────────────────
    std::string loading_model_name;
    std::thread loading_thread;

    // ── Transcription components (owned by this App) ───────────────────────────
    AudioQueue                      audio_queue;
    TranscriptStore                 store;
    std::atomic<bool>               is_paused{false};
    std::unique_ptr<VAD>            vad;
    std::unique_ptr<AudioCapture>   capture;
    std::unique_ptr<Transcriber>    transcriber;

    // ── Transcription TUI state ───────────────────────────────────────────────
    int         scroll_offset = 0;
    bool        save_overlay  = false;
    bool        quit_to_menu  = false;   // true when overlay was opened via Q
    std::string save_filename = makeTimestampFilename(save_dir);
    std::string saved_hint;
    int         saved_hint_ttl = 0;

    // ── Input components ──────────────────────────────────────────────────────
    InputOption iopt; iopt.multiline = false;
    auto filename_input  = Input(&save_filename,  "grabacion-...", iopt);
    auto save_dir_input  = Input(&temp_save_dir,  "grabaciones",   iopt);
    auto root_layout     = Container::Vertical({filename_input, save_dir_input});

    // ── Stop transcription and return to menu ─────────────────────────────────
    auto stopAndGoToMenu = [&]() {
        // Synchronously stop capture first so no more audio is pushed
        if (capture) capture->stop();
        // Stop transcriber (joins worker thread — may block briefly)
        if (transcriber) transcriber->stop();
        capture.reset();
        transcriber.reset();
        vad.reset();
        audio_queue.reset();   // clear shutdown flag for next session
        store.clear();
        is_paused.store(false);
        scroll_offset = 0;
        save_overlay  = false;
        quit_to_menu  = false;
        // Regenerate default filename for next session
        save_filename = makeTimestampFilename(save_dir);
        state.store(State::Menu);
        app.Post(Closure([]{}));
    };

    // ── Renderer ──────────────────────────────────────────────────────────────
    auto root = Renderer(root_layout, [&] {
        State s = state.load();

        // Only request continuous frames when we need live updates.
        if (s == State::Loading || s == State::Transcribing) {
            app.RequestAnimationFrame();
        }
        // Spinner index: advances ~10fps using wall-clock time
        using namespace std::chrono;
        int sf = (int)(duration_cast<milliseconds>(
            steady_clock::now().time_since_epoch()).count() / 100) % 10;

        // ════════════════════ MENU ══════════════════════════════════════════
        if (s == State::Menu) {
            auto header = hbox({
                text(" WhisperCLI ") | bold | color(Color::Cyan) | inverted,
                filler(),
                text(" v2 ") | dim,
            });

            Elements model_rows;
            for (int i = 0; i < (int)kModels.size(); ++i) {
                const auto& m  = kModels[i];
                DlState     ds = dl_state[i].load();
                bool inst = (ds == DlState::Done) || modelInstalled(m.filename);

                Element status_elem;
                if (ds == DlState::Downloading) {
                    status_elem = hbox({ text(kSpinner[sf]) | color(Color::Yellow),
                                        text(" descargando...") | color(Color::Yellow) });
                } else if (ds == DlState::Error) {
                    status_elem = text("✗ error") | color(Color::Red);
                } else if (inst) {
                    status_elem = text("✓ instalado") | color(Color::Green);
                } else {
                    status_elem = text("  no instalado") | dim;
                }

                bool sel = (i == model_idx);
                auto row = hbox({
                    text((sel ? " ▶ " : "   ") + m.name) | (sel ? bold : dim)
                        | size(WIDTH, EQUAL, 16),
                    text(m.size_str) | size(WIDTH, EQUAL, 10) | dim,
                    status_elem,
                });
                if (sel && on_models) row = row | inverted;
                model_rows.push_back(row);
            }

            auto model_section = window(text(" Modelos ") | bold,
                                        vbox(std::move(model_rows)));

            bool cur_inst = modelInstalled(kModels[model_idx].filename);
            auto actions = hbox({
                text("  "),
                text("[D]") | bold | color(Color::Cyan),
                text(" Descargar   "),
                text("[X]") | bold | color(Color::Red),
                text(" Borrar    "),
                text("Seleccionado: ") | dim,
                text(kModels[model_idx].name) | bold,
                (cur_inst ? text(" ✓") | color(Color::Green)
                           : text(" — no instalado") | dim),
            });

            // Destination folder display
            auto dest_section = hbox({
                text("  "),
                text("[F]") | bold | color(Color::Yellow),
                text(" Carpeta: ") | dim,
                text(save_dir + "/") | bold,
            });

            Elements lang_rows;
            for (int i = 0; i < (int)kLangs.size(); ++i) {
                bool sel = (i == lang_idx);
                auto row = hbox({
                    text(sel ? " ▶ " : "   "),
                    text(kLangs[i].first)  | size(WIDTH, EQUAL, 6) | (sel ? bold : dim),
                    text(kLangs[i].second) | dim,
                });
                if (sel && !on_models) row = row | inverted;
                lang_rows.push_back(row);
            }
            auto lang_section = window(text(" Idioma ") | bold,
                                       vbox(std::move(lang_rows)));

            Element err_elem = menu_error.empty()
                ? text("")
                : (text("  ✗ " + menu_error) | color(Color::Red));

            auto bottom = hbox({
                text(" Tab") | bold | color(Color::Cyan), text("=sección  "),
                text("↑↓") | bold | color(Color::Cyan), text("=navegar  "),
                text("ENTER") | bold | color(Color::Green), text("=iniciar  "),
                text("F") | bold | color(Color::Yellow), text("=carpeta  "),
                text("Q") | bold | color(Color::Red), text("=salir"),
            }) | dim;

            auto main_menu = vbox({
                header,
                separator(),
                hbox({
                    vbox({ model_section | flex, actions, dest_section,
                           err_elem, text("") }) | flex,
                    separator(),
                    lang_section,
                }) | flex,
                separator(),
                bottom,
            });

            if (!folder_overlay) return main_menu;

            // ── Folder edit overlay ──────────────────────────────────────────
            auto overlay = window(
                text(" Carpeta de grabaciones ") | bold,
                vbox({
                    text(""),
                    hbox({ text("  Carpeta: "),
                           save_dir_input->Render() | flex }) | border,
                    text("  (las grabaciones se guardarán en esta carpeta)") | dim,
                    text(""),
                    hbox({
                        text("  "),
                        text("ENTER") | bold | color(Color::Green),
                        text(" = Confirmar       "),
                        text("ESC") | bold | color(Color::Yellow),
                        text(" = Cancelar"),
                    }) | dim,
                    text(""),
                })
            ) | center;
            return dbox({ main_menu, overlay });
        }

        // ════════════════════ LOADING ════════════════════════════════════════
        if (s == State::Loading) {
            auto spinner_elem = text(std::string(kSpinner[sf]) + " ") | color(Color::Yellow);
            return vbox({
                filler(),
                hbox({
                    filler(),
                    vbox({
                        hbox({ spinner_elem, text(" Cargando modelo: ") | bold,
                               text(loading_model_name) | color(Color::Cyan) }),
                        text("  Esto puede tardar unos segundos...") | dim,
                    }),
                    filler(),
                }),
                filler(),
            });
        }

        // ════════════════════ TRANSCRIBING ═══════════════════════════════════
        float level = capture ? capture->rmsLevel() : 0.f;
        auto vu = vuMeter(level);

        auto lines = store.snapshot();
        Elements elems;
        int total    = (int)lines.size();
        // Compute available content lines dynamically so the view adapts to
        // terminal size and never clips the newest lines at the bottom.
        // Overhead: VU(1) + sep(1) + window_border_top(1) + window_border_bot(1)
        //         + sep(1) + status(1) = 6
        int max_lines = std::max(3, Terminal::Size().dimy - 6);
        int start    = std::max(0, total - max_lines - scroll_offset);
        int end      = std::max(0, total - scroll_offset);

        if (lines.empty()) {
            elems.push_back(
                text(" Escuchando... habla para comenzar la transcripción.") | dim);
        } else {
            for (int i = start; i < end; ++i) {
                elems.push_back(
                    (i == total - 1 && scroll_offset == 0)
                    ? text(" " + lines[i]) | bold
                    : text(" " + lines[i]) | dim);
            }
        }

        auto transcript_box = window(
            hbox({ text(" Transcripción "),
                   text(std::to_string(total) + " líneas") | dim }),
            vbox(std::move(elems)) | flex);

        bool paused = is_paused.load();
        std::string hint = paused
            ? "  espacio=reanudar   q=menú   ↑↓=scroll"
            : "  espacio=guardar    q=menú   ↑↓=scroll";
        if (!saved_hint.empty()) hint += "   " + saved_hint;

        auto status = hbox({
            text(paused ? " PAUSADO " : " GRABANDO ") | bold
                | color(paused ? Color::Yellow : Color::Green) | inverted,
            text(hint) | dim,
            filler(),
            text(scroll_offset > 0
                ? " [+"+std::to_string(scroll_offset)+"] " : "")
                | color(Color::Yellow),
        });

        if (saved_hint_ttl > 0 && --saved_hint_ttl == 0) saved_hint.clear();

        auto main_ui = vbox({
            vu,
            separator(),
            transcript_box | flex,
            separator(),
            status,
        });

        if (save_overlay) {
            std::string overlay_title = quit_to_menu
                ? " Guardar antes de salir "
                : " Guardar transcripción ";
            auto overlay = window(
                text(overlay_title) | bold,
                vbox({
                    text(""),
                    hbox({ text("  Archivo: "),
                           filename_input->Render() | flex }) | border,
                    text(""),
                    hbox({
                        text("  "),
                        text("ENTER") | bold | color(Color::Green),
                        text(quit_to_menu ? " = Guardar y volver  " : " = Guardar y reanudar  "),
                        text("ESC") | bold | color(Color::Yellow),
                        text(quit_to_menu ? " = Volver sin guardar" : " = Reanudar sin guardar"),
                    }) | dim,
                    text(""),
                })
            ) | center;
            return dbox({ main_ui, overlay });
        }

        return main_ui;
    });

    // ── Event handler ─────────────────────────────────────────────────────────
    root = CatchEvent(root, [&](Event event) -> bool {
        State s = state.load();

        // ─── Menu events ──────────────────────────────────────────────────────
        if (s == State::Menu) {
            // Folder overlay: let input consume keys, only intercept ENTER/ESC
            if (folder_overlay) {
                if (event == Event::Return) {
                    save_dir     = temp_save_dir;
                    save_filename = makeTimestampFilename(save_dir);
                    folder_overlay = false;
                    return true;
                }
                if (event == Event::Escape) {
                    temp_save_dir = save_dir;  // discard edits
                    folder_overlay = false;
                    return true;
                }
                return false;  // let save_dir_input consume the rest
            }

            if (event == Event::Character('q') || event == Event::Character('Q')) {
                app.Exit(); return true;
            }
            if (event == Event::Tab || event == Event::TabReverse) {
                on_models = !on_models; return true;
            }
            if (event == Event::ArrowUp) {
                if (on_models) model_idx = std::max(0, model_idx - 1);
                else           lang_idx  = std::max(0, lang_idx  - 1);
                return true;
            }
            if (event == Event::ArrowDown) {
                if (on_models) model_idx = std::min((int)kModels.size()-1, model_idx+1);
                else           lang_idx  = std::min((int)kLangs.size()-1,  lang_idx +1);
                return true;
            }
            if (event == Event::Character('f') || event == Event::Character('F')) {
                temp_save_dir  = save_dir;
                folder_overlay = true;
                return true;
            }
            if (event == Event::Character('d') || event == Event::Character('D')) {
                int idx = model_idx;
                if (dl_state[idx].load() != DlState::Downloading &&
                    !modelInstalled(kModels[idx].filename)) {
                    dl_state[idx].store(DlState::Downloading);
                    if (dl_threads[idx].joinable()) dl_threads[idx].join();
                    dl_threads[idx] = std::thread([&, idx] {
                        std::string cmd =
                            "bash extern/whisper.cpp/models/download-ggml-model.sh "
                            + kModels[idx].name + " models/";
                        int ret = std::system(cmd.c_str());
                        dl_state[idx].store(ret == 0 ? DlState::Done : DlState::Error);
                    });
                }
                return true;
            }
            if (event == Event::Character('x') || event == Event::Character('X')) {
                int idx = model_idx;
                std::string path = "models/" + kModels[idx].filename;
                if (modelInstalled(kModels[idx].filename)) {
                    std::remove(path.c_str());
                    dl_state[idx].store(DlState::Idle);
                }
                return true;
            }
            if (event == Event::Return) {
                int idx = model_idx;
                if (!modelInstalled(kModels[idx].filename)) {
                    menu_error = "Modelo no instalado. Pulsa D para descargar.";
                    return true;
                }
                menu_error.clear();
                loading_model_name = kModels[idx].name;
                std::string model_path = "models/" + kModels[idx].filename;
                std::string language   = kLangs[lang_idx].first;
                // Regenerate timestamp filename for this session
                save_filename = makeTimestampFilename(save_dir);
                state.store(State::Loading);

                if (loading_thread.joinable()) loading_thread.join();
                loading_thread = std::thread([&, model_path, language] {
                    // Build VAD
                    VAD::Config vcfg;
                    vcfg.rms_threshold = cfg_.vad_threshold;
                    vad = std::make_unique<VAD>(vcfg);

                    // Build transcriber
                    Transcriber::Config tcfg;
                    tcfg.model_path = model_path;
                    tcfg.language   = language;
                    tcfg.use_gpu    = cfg_.use_gpu;
                    tcfg.n_threads  = cfg_.n_threads;

                    auto* vad_raw       = vad.get();
                    auto* queue_ptr     = &audio_queue;
                    auto* is_paused_ptr = &is_paused;

                    transcriber = std::make_unique<Transcriber>(
                        tcfg, audio_queue, store,
                        [&app] { app.Post(Closure([]{})); }
                    );

                    if (!transcriber->init()) {
                        menu_error = transcriber->lastError();
                        transcriber.reset();
                        vad.reset();
                        state.store(State::Menu);
                        app.Post(Closure([]{}));
                        return;
                    }

                    // Build audio capture
                    capture = std::make_unique<AudioCapture>(
                        [vad_raw, queue_ptr, is_paused_ptr]
                        (const float* samples, uint32_t frames) {
                            if (is_paused_ptr->load(std::memory_order_relaxed)) return;
                            if (vad_raw->process(samples, (int)frames)) {
                                std::vector<float> chunk;
                                vad_raw->drainBuffer(chunk);
                                if (!chunk.empty()) {
                                    queue_ptr->push(std::move(chunk));
                                }
                            }
                        }
                    );

                    if (!capture->start()) {
                        menu_error = "No se pudo abrir el micrófono.";
                        transcriber.reset();
                        capture.reset();
                        vad.reset();
                        state.store(State::Menu);
                        app.Post(Closure([]{}));
                        return;
                    }

                    transcriber->start();
                    state.store(State::Transcribing);
                    app.Post(Closure([]{}));
                });
                return true;
            }
            return false;
        }

        // ─── Loading events (ignore most input) ───────────────────────────────
        if (s == State::Loading) {
            return true; // swallow all input while loading
        }

        // ─── Transcription events ─────────────────────────────────────────────

        // Q: save overlay → return to menu
        if (event == Event::Character('q') || event == Event::Character('Q')) {
            if (save_overlay) return false;
            is_paused.store(true);
            if (capture) capture->setPaused(true);
            quit_to_menu = true;
            save_overlay = true;
            return true;
        }

        // Overlay: confirm save
        if (save_overlay && event == Event::Return) {
            if (!save_filename.empty()) {
                saveToFile(save_filename, store.snapshot());
                saved_hint     = "[guardado: " + save_filename + "]";
                saved_hint_ttl = 80;
            }
            if (quit_to_menu) {
                stopAndGoToMenu();
            } else {
                save_overlay = false;
                is_paused.store(false);
                if (capture) capture->setPaused(false);
            }
            return true;
        }
        // Overlay: cancel
        if (save_overlay && event == Event::Escape) {
            if (quit_to_menu) {
                stopAndGoToMenu();
            } else {
                save_overlay = false;
                is_paused.store(false);
                if (capture) capture->setPaused(false);
            }
            return true;
        }
        // Let overlay input consume keys
        if (save_overlay) return false;

        // Space: pause → show save overlay (resume after)
        if (event == Event::Character(' ')) {
            bool paused = is_paused.load();
            if (!paused) {
                is_paused.store(true);
                if (capture) capture->setPaused(true);
                quit_to_menu = false;
                save_overlay = true;
            } else {
                is_paused.store(false);
                if (capture) capture->setPaused(false);
            }
            return true;
        }

        if (event == Event::ArrowUp)   { ++scroll_offset; return true; }
        if (event == Event::ArrowDown) { scroll_offset = std::max(0, scroll_offset-1); return true; }
        if (event == Event::Home)      { scroll_offset = 0; return true; }

        return false;
    });

    app.Loop(root);

    // ── Teardown ──────────────────────────────────────────────────────────────

    if (loading_thread.joinable()) loading_thread.join();

    if (transcriber) transcriber->stop();
    if (capture)     capture->stop();
    audio_queue.shutdown();

    for (auto& t : dl_threads) { if (t.joinable()) t.join(); }
}
