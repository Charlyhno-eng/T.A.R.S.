cmake_minimum_required(VERSION 3.28)
project(TARS LANGUAGES C CXX)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network DBus)
find_package(X11 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PulseAudio REQUIRED IMPORTED_TARGET libpulse)

include(FetchContent)
set(BUILD_SHARED_LIBS OFF)
set(GGML_NATIVE OFF CACHE BOOL "")
set(LLAMA_BUILD_COMMON ON CACHE BOOL "")
set(LLAMA_BUILD_SERVER ON CACHE BOOL "")
set(LLAMA_BUILD_TOOLS ON CACHE BOOL "")
set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "")
set(LLAMA_BUILD_TESTS OFF CACHE BOOL "")
set(LLAMA_BUILD_UI OFF CACHE BOOL "")
set(LLAMA_USE_PREBUILT_UI OFF CACHE BOOL "")
set(LLAMA_CURL OFF CACHE BOOL "")
set(MTMD_VIDEO OFF CACHE BOOL "")
FetchContent_Declare(llama_cpp
    URL https://codeload.github.com/ggml-org/llama.cpp/tar.gz/fd27b2034905f8dadd8bd6d2cc44595f4929d391
    URL_HASH SHA256=96776d488056fffdb103949dd69150b2f78c939ec632c29f66fa70263cc9da1c
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(llama_cpp)

# The voice assistant only needs the audio parts of the official projector.
# Build a copy of the pinned loader so the upstream sources and GGUF stay intact.
set(mtmd_clip "${llama_cpp_SOURCE_DIR}/tools/mtmd/clip.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${mtmd_clip}")
file(READ "${mtmd_clip}" mtmd_clip_source)
set(mtmd_vision_init "if (loader.has_vision) {\n            ctx_vision = new clip_ctx(ctx_params);")
string(REPLACE "${mtmd_vision_init}"
    "if (loader.has_vision && !loader.has_audio) {\n            ctx_vision = new clip_ctx(ctx_params);"
    mtmd_audio_source "${mtmd_clip_source}")
if(mtmd_audio_source STREQUAL mtmd_clip_source)
    message(FATAL_ERROR "Could not disable the unused vision encoder in the pinned llama.cpp.")
endif()
set(mtmd_audio_clip "${CMAKE_CURRENT_BINARY_DIR}/mtmd-audio-clip.cpp")
file(CONFIGURE OUTPUT "${mtmd_audio_clip}" CONTENT "${mtmd_audio_source}" @ONLY)
get_target_property(mtmd_sources mtmd SOURCES)
list(REMOVE_ITEM mtmd_sources clip.cpp)
set_property(TARGET mtmd PROPERTY SOURCES "${mtmd_sources};${mtmd_audio_clip}")
set_source_files_properties("${mtmd_audio_clip}" TARGET_DIRECTORY mtmd
    PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)

# LFM3 TTS predicts codec frames from hidden states and skips text sampling.
# Prioritize the first audio frames, then let text generation catch up.
set(tars_server_context "${llama_cpp_SOURCE_DIR}/tools/server/server-context.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${tars_server_context}")
file(READ "${tars_server_context}" tars_server_source)
set(tts_schedule "            process_tts_slots();")
string(REPLACE "${tts_schedule}" [=[            process_tts_slots();
            process_tts_slots(true);
            process_tts_slots(true);]=] tars_server_scheduled "${tars_server_source}")
set(tts_slot [=[    void process_tts_slots() {
        iterate(slots, [&](server_slot & slot) {
            if (!slot.is_processing() || slot.task->type != SERVER_TASK_TYPE_TTS) {
                return;
            }
]=])
string(REPLACE "${tts_slot}" [=[    void process_tts_slots(bool prioritize_start = false) {
        iterate(slots, [&](server_slot & slot) {
            if (!slot.is_processing() || slot.task->type != SERVER_TASK_TYPE_TTS) {
                return;
            }
            const bool lfm3 = mtmd_gen_audio_get_info(mctx).type == MTMD_GEN_AUDIO_TYPE_LFM3A;
            if (prioritize_start && (!lfm3 || slot.tts.n_decoded >= 8)) {
                return;
            }
]=] tars_server_patched "${tars_server_scheduled}")
if(tars_server_scheduled STREQUAL tars_server_source OR tars_server_patched STREQUAL tars_server_scheduled)
    message(FATAL_ERROR "Could not tune the pinned llama.cpp TTS scheduler.")
endif()
set(tts_sampling "                    slot.tts.sampled = common_sampler_sample(slot.smpl.get(), ctx_tgt, -1);
                    common_sampler_accept(slot.smpl.get(), slot.tts.sampled, true);")
string(REPLACE "${tts_sampling}" [=[                    if (!lfm3) {
                        slot.tts.sampled = common_sampler_sample(slot.smpl.get(), ctx_tgt, -1);
                        common_sampler_accept(slot.smpl.get(), slot.tts.sampled, true);
                    }]=] tars_server_sampled "${tars_server_patched}")
set(tts_post_sampling "            if (!stop) {
                slot.tts.sampled = common_sampler_sample")
string(REPLACE "${tts_post_sampling}"
    "            if (!stop && !lfm3) {
                slot.tts.sampled = common_sampler_sample"
    tars_server_generated "${tars_server_sampled}")
if(tars_server_sampled STREQUAL tars_server_patched OR tars_server_generated STREQUAL tars_server_sampled)
    message(FATAL_ERROR "Could not remove unused text sampling from the pinned llama.cpp TTS.")
endif()
set(tars_server_cpp "${CMAKE_CURRENT_BINARY_DIR}/tars-server-context.cpp")
file(CONFIGURE OUTPUT "${tars_server_cpp}" CONTENT "${tars_server_generated}" @ONLY)
get_target_property(tars_server_sources server-context SOURCES)
list(REMOVE_ITEM tars_server_sources server-context.cpp)
set_property(TARGET server-context PROPERTY SOURCES "${tars_server_sources};${tars_server_cpp}")
target_include_directories(server-context PRIVATE "${llama_cpp_SOURCE_DIR}/tools/server")

add_executable(tars src/main.cpp src/audio.cpp src/model.cpp src/shortcut.cpp src/transcription.cpp src/tray.cpp)
set_target_properties(tars PROPERTIES AUTOMOC ON)
target_include_directories(tars SYSTEM PRIVATE "${llama_cpp_SOURCE_DIR}/vendor/cpp-httplib")
target_link_libraries(tars PRIVATE Qt6::Network Qt6::DBus X11::X11 PkgConfig::PulseAudio cpp-httplib)
# Keep only the client code used by the voice service from the shared static HTTP library.
target_compile_options(cpp-httplib PRIVATE -ffunction-sections -fdata-sections)
target_link_options(tars PRIVATE -Wl,--gc-sections)
qt_add_resources(tars "voice_assets"
    PREFIX "/"
    FILES assets/waiting-fr.f32le assets/waiting-en.f32le assets/tray-icon.argb
)

add_executable(tars-window src/window.cpp src/interface.cpp)
set_target_properties(tars-window PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
target_link_libraries(tars-window PRIVATE Qt6::Widgets)
qt_add_resources(tars-window "visuals"
    PREFIX "/"
    FILES assets/tars-mascot.png
)
foreach(target tars tars-window)
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
endforeach()
add_dependencies(tars llama-server tars-window)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "Utilisez un dossier de compilation séparé, par exemple build/.")
endif()
file(MAKE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/models")
file(CREATE_LINK "${CMAKE_CURRENT_SOURCE_DIR}/models" "${CMAKE_CURRENT_BINARY_DIR}/models" SYMBOLIC)

install(TARGETS tars RUNTIME DESTINATION .)
install(TARGETS tars-window RUNTIME DESTINATION bin)
install(PROGRAMS "$<TARGET_FILE:llama-server>" DESTINATION bin)
install(PROGRAMS packaging/install.sh DESTINATION .)
install(FILES assets/tars-mascot.png LICENSE DESTINATION .)
install(FILES "${llama_cpp_SOURCE_DIR}/LICENSE" DESTINATION . RENAME LICENSE.llama.cpp)
install(FILES "${llama_cpp_SOURCE_DIR}/vendor/cpp-httplib/LICENSE" DESTINATION . RENAME LICENSE.cpp-httplib)

set(CPACK_GENERATOR TGZ)
set(CPACK_PACKAGE_FILE_NAME "TARS-Linux-${CMAKE_SYSTEM_PROCESSOR}")
include(CPack)
