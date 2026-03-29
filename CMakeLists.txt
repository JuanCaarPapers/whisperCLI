cmake_minimum_required(VERSION 3.21)
project(whisperCLI VERSION 0.1.0 LANGUAGES C CXX OBJC OBJCXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# ─── whisper.cpp with Metal GPU (Apple Silicon) ──────────────────────────────
set(GGML_METAL                ON  CACHE BOOL "" FORCE)
set(GGML_METAL_EMBED_LIBRARY  ON  CACHE BOOL "" FORCE)
set(WHISPER_BUILD_TESTS       OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_EXAMPLES    OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_SERVER      OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS         OFF CACHE BOOL "" FORCE)
add_subdirectory(extern/whisper.cpp)

# whisper.cpp's ggml-metal-device.m uses implicit void* casts that newer
# Clang (16+) rejects as errors. Suppress for that specific file only.
if(APPLE)
    set_source_files_properties(
        extern/whisper.cpp/ggml/src/ggml-metal/ggml-metal-device.m
        PROPERTIES COMPILE_FLAGS "-Wno-incompatible-pointer-types"
    )
endif()

# ─── FTXUI ───────────────────────────────────────────────────────────────────
set(FTXUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(FTXUI_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(FTXUI_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
add_subdirectory(extern/ftxui)

# ─── CLI11 (header-only) ─────────────────────────────────────────────────────
add_subdirectory(extern/CLI11)

# ─── miniaudio (single .c with MINIAUDIO_IMPLEMENTATION already defined) ─────
add_library(miniaudio OBJECT extern/miniaudio/miniaudio.c)
target_include_directories(miniaudio PUBLIC extern/miniaudio)
set_source_files_properties(extern/miniaudio/miniaudio.c
    PROPERTIES COMPILE_FLAGS "-Wno-everything")

# ─── Main executable ─────────────────────────────────────────────────────────
add_executable(whisperCLI
    src/main.cpp
    src/App.cpp
    src/AudioCapture.cpp
    src/VAD.cpp
    src/AudioQueue.cpp
    src/TranscriptStore.cpp
    src/Transcriber.cpp
)

target_include_directories(whisperCLI PRIVATE include)

target_link_libraries(whisperCLI PRIVATE
    whisper
    ftxui::component
    ftxui::dom
    ftxui::screen
    CLI11::CLI11
    miniaudio
    "-framework CoreAudio"
    "-framework AudioUnit"
    "-framework AudioToolbox"
    "-framework Foundation"
    "-framework Metal"
    "-framework MetalKit"
)

# arm64 only (Apple Silicon)
set_target_properties(whisperCLI PROPERTIES
    OSX_ARCHITECTURES "arm64"
)

target_compile_options(whisperCLI PRIVATE
    -O3
    -march=armv8-a+fp+simd
    -Wall
    -Wextra
    -Wno-unused-parameter
)
