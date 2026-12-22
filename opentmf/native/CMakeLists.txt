# The native part of the tmvs-look package for OpenTMF: the TMVS menu as a plugin (opentmf_plugin.h ABI 1.1 through the
# Horizon SDK's horizon_on_opentmf.h), next to the shader pack in opentmf/tmvs-look.
#
#   Windows x64 (x64 Native Tools prompt, or build.cmd):
#     cmake -S opentmf/native -B G:/Coding/_build/tmvs-menu/x64 -G Ninja -DCMAKE_BUILD_TYPE=Release
#     cmake --build G:/Coding/_build/tmvs-menu/x64 && ctest --test-dir G:/Coding/_build/tmvs-menu/x64
#   Linux x64 (WSL, build_linux.sh): the same with g++, tests run there too.
#   Android arm64 (NDK; compile and link only):
#     cmake ... -DCMAKE_TOOLCHAIN_FILE=%ANDROID_NDK%/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a
#               -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static
#
# HORIZON_HOST: an export of horizon-host (its include/, ui-core/, sdk/opentmf/ and third_party/imgui, stb).
# Output: <build>/out/tmvs-look.dll or libtmvs-look.so; tools/opentmf/package.py puts it into the package.
cmake_minimum_required(VERSION 3.20)
project(tmvs_look_opentmf LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# one static runtime per plugin on Windows (opentmf_imgui.h: ImGui memory goes through the host's allocator)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(HORIZON_HOST "G:/Coding/_build/tmvs-menu/hh" CACHE PATH "horizon-host export (SDK, ui-core, imgui, stb)")
set(PACK ${CMAKE_CURRENT_SOURCE_DIR}/../tmvs-look)
file(READ ${PACK}/plugin.json MANIFEST)
string(JSON TMVS_VERSION GET "${MANIFEST}" version)
message(STATUS "tmvs-look ${TMVS_VERSION}, horizon-host at ${HORIZON_HOST}")

# From 1.0.5 on the adapter tells a plugin that is switched on again about the map it missed. Older ones do not, and a
# best run would be saved for the map before (tests/review_part.h).
file(READ ${HORIZON_HOST}/ui-core/VERSION UI_CORE_VERSION)
string(STRIP "${UI_CORE_VERSION}" UI_CORE_VERSION)
if(UI_CORE_VERSION VERSION_LESS 1.0.5)
    message(FATAL_ERROR "${HORIZON_HOST} is horizon-host at ui-core ${UI_CORE_VERSION}; export the tag ui-core-v1.0.5 or newer")
endif()

set(IMGUI ${HORIZON_HOST}/third_party/imgui)
add_library(imgui STATIC ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp ${IMGUI}/imgui_widgets.cpp)
target_include_directories(imgui SYSTEM PUBLIC ${IMGUI})

# stb_image (vendored, not ours) without our warning flags
add_library(tmvs_thumbs STATIC src/thumbs.cpp)
target_include_directories(tmvs_thumbs PRIVATE ${HORIZON_HOST}/third_party/stb ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)

if(ANDROID OR NOT CMAKE_SYSTEM_NAME STREQUAL CMAKE_HOST_SYSTEM_NAME)
    set(TMVS_RUN_TESTS OFF)
else()
    set(TMVS_RUN_TESTS ON)
endif()
enable_testing()

function(tmvs_flags target)
    # OpenTMF's header first (ABI 1.1, ca9ba34); the SDK's copy under sdk/opentmf/tests is older.
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/opentmf ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${HORIZON_HOST}/sdk/opentmf ${HORIZON_HOST}/include ${HORIZON_HOST}/ui-core/include)
    target_compile_definitions(${target} PRIVATE HORIZON_EXPORT= OTMF_PLUGIN_BUILD HZ_OPENTMF TMVS_VERSION="${TMVS_VERSION}")
    if(WIN32)
        target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
    endif()
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX /utf-8 /EHsc /external:W0)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -Wno-missing-field-initializers -Wno-invalid-offsetof)
    endif()
endfunction()

set(MODEL src/tmvs_model.cpp src/tmvs_tables.cpp src/files.cpp)
# auto quality; the Misc page's tools (split times, finish effects) with the race from the plugin API
set(FEATURES src/autoquality.cpp src/plugin_log.cpp src/race.cpp src/misc.cpp src/splits.cpp src/confetti.cpp src/replay.cpp
    src/clips.cpp src/clip_runs.cpp src/clips_host.cpp) # the clips; the recorder is OpenTMF's
# photo.cpp: photo mode's panel and the compare split's bar
set(PLUGIN src/opentmf_main.cpp src/menu_pages.cpp src/tmvs_ui.cpp src/photo.cpp src/cost.cpp src/packs.cpp src/gpu_passes.cpp src/clips_page.cpp ${FEATURES} ${MODEL})

# The library OpenTMF loads: only otmf_plugin_info and otmf_plugin_init exported; on ELF OpenTMF's rules
# (opentmf_imgui.h): hidden symbols, ImGui and libc++ kept inside, -Bsymbolic, stripped.
add_library(tmvs_look SHARED ${PLUGIN})
tmvs_flags(tmvs_look)
target_link_libraries(tmvs_look PRIVATE imgui tmvs_thumbs)
# tmvs-look.dll; libtmvs-look.so (Android: the host copies every lib*.so of a package, PLUGIN-API 6.10)
set_target_properties(tmvs_look PROPERTIES OUTPUT_NAME tmvs-look
                      LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/out RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/out)
if(MSVC)
    # no .pdb path in the DLL, no import library next to it
    target_link_options(tmvs_look PRIVATE /DEBUG:NONE /NOIMPLIB /PDBALTPATH:none)
else()
    set_target_properties(tmvs_look PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
    target_link_options(tmvs_look PRIVATE -s -Wl,--exclude-libs,ALL -Wl,-Bsymbolic -Wl,--no-undefined
        -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/otmf_exports.map)
    if(NOT ANDROID)
        # Linux x64: libstdc++ and libgcc inside, so the .so needs only glibc
        target_link_options(tmvs_look PRIVATE -static-libstdc++ -static-libgcc)
        target_link_libraries(tmvs_look PRIVATE dl pthread)
    endif()
endif()

# The menu's model (config.cpp's port) alone.
add_executable(tmvs_model_test tests/model_test.cpp ${MODEL})
tmvs_flags(tmvs_model_test)
target_compile_definitions(tmvs_model_test PRIVATE TMVS_CODES="${CMAKE_CURRENT_SOURCE_DIR}/tests/tmvs_codes.txt")

# The plugin with a fake OpenTMF host that has the shader API (set_look/get_look emulated as PLUGIN-API 8.4 says).
add_executable(tmvs_host_test tests/fake_host_test.cpp ${PLUGIN})
tmvs_flags(tmvs_host_test)
target_link_libraries(tmvs_host_test PRIVATE imgui tmvs_thumbs)
target_compile_definitions(tmvs_host_test PRIVATE TMVS_TEST_HOOKS TMVS_PACK="${PACK}" TMVS_TEST_THUMBS="${CMAKE_CURRENT_SOURCE_DIR}/../../thumbnails")

# Auto quality on made-up frame sequences; the replay reader (files or folders as arguments: real replays too).
add_executable(tmvs_autoquality_test tests/autoquality_test.cpp src/autoquality.cpp src/gpu_passes.cpp src/cost.cpp src/plugin_log.cpp ${MODEL})
tmvs_flags(tmvs_autoquality_test)
add_executable(tmvs_replay_test tests/replay_test.cpp src/tmvs_ui.cpp src/cost.cpp ${FEATURES} ${MODEL})
tmvs_flags(tmvs_replay_test)
target_link_libraries(tmvs_replay_test PRIVATE imgui tmvs_thumbs)
# The clips: tools/clipstest.cpp's cases for the runs and names, then whole races against a made-up recorder.
add_executable(tmvs_clips_test tests/clips_test.cpp src/tmvs_ui.cpp src/cost.cpp ${FEATURES} ${MODEL})
tmvs_flags(tmvs_clips_test)
target_link_libraries(tmvs_clips_test PRIVATE imgui tmvs_thumbs)

if(TMVS_RUN_TESTS)
    add_test(NAME tmvs_autoquality_test COMMAND tmvs_autoquality_test)
    add_test(NAME tmvs_replay_test COMMAND tmvs_replay_test)
    add_test(NAME tmvs_clips_test COMMAND tmvs_clips_test ${CMAKE_BINARY_DIR}/clips_test_data)
    add_test(NAME tmvs_model_test COMMAND tmvs_model_test ${CMAKE_BINARY_DIR}/model_test_data)
    add_test(NAME tmvs_host_test COMMAND tmvs_host_test ${CMAKE_BINARY_DIR}/host_test_data)
    # the process ends with the library loaded and split times on: exit code 0
    add_test(NAME tmvs_exit_test COMMAND tmvs_host_test ${CMAKE_BINARY_DIR}/exit_test_data --exit $<TARGET_FILE:tmvs_look>)
    add_test(NAME tmvs_exit_shutdown_test COMMAND tmvs_host_test ${CMAKE_BINARY_DIR}/exit_shutdown_test_data --exit $<TARGET_FILE:tmvs_look> shutdown)
endif()
