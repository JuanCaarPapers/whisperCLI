#include <CLI/CLI.hpp>
#include <thread>
#include "App.hpp"

int main(int argc, char** argv) {
    CLI::App cli{"whisperCLI — transcripción en tiempo real"};

    WhisperApp::Config cfg;
    bool no_gpu = false;

    cli.add_option("-o,--output",     cfg.output_path,
        "Guardar transcripción en archivo al salir");
    cli.add_flag  ("--no-gpu",        no_gpu,
        "Desactivar Metal GPU (usar solo CPU)");
    cli.add_option("-t,--threads",    cfg.n_threads,
        "Hilos CPU para el encoder [default: 4]");
    cli.add_option("--vad-threshold", cfg.vad_threshold,
        "Umbral de energía RMS [default: 0.010]");

    CLI11_PARSE(cli, argc, argv);
    cfg.use_gpu = !no_gpu;

    WhisperApp app(cfg);
    app.run();
    return 0;
}
