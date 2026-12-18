# tmvs_smoothreplay: 100 Hz replay copies (tools/smoothreplay/smoothreplay.cpp). A project of its own:
# it is 64-bit (ForeverValidator's fv_shim.dll is), the mod is 32-bit (-A Win32).
#   cmake -S tools/smoothreplay -B <build> -A x64 && cmake --build <build> --config Release
#   ctest --test-dir <build> -C Release    (needs fv_shim.dll, the TMUF packs and replays in
#                                           Documents\TrackMania\Tracks\Replays; else skipped)
cmake_minimum_required(VERSION 3.21)
project(tmvs_smoothreplay LANGUAGES CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "tmvs_smoothreplay loads the 64-bit fv_shim.dll: configure with -A x64.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
cmake_policy(SET CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
FetchContent_Declare(
  stb
  GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG 2c980bb59875b0d32144a71867fbdebb2f77cd20
)
FetchContent_MakeAvailable(stb)

get_filename_component(TMVS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
add_executable(tmvs_smoothreplay smoothreplay.cpp
  "${TMVS_ROOT}/src/misc/smoothghost.cpp"
  "${TMVS_ROOT}/src/misc/replay.cpp"
  "${TMVS_ROOT}/src/image.cpp")
# The file users see: tmvs_replay100hz.exe (the Video page's 100 Hz replay looks for it).
set_target_properties(tmvs_smoothreplay PROPERTIES OUTPUT_NAME tmvs_replay100hz)
target_include_directories(tmvs_smoothreplay PRIVATE "${TMVS_ROOT}/src" ${stb_SOURCE_DIR})
target_compile_definitions(tmvs_smoothreplay PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
target_compile_options(tmvs_smoothreplay PRIVATE /W4 /EHsc /permissive- /utf-8)

# The test on your own replays: tools/smoothreplay/test_smoothreplay.py (copies to the build folder only).
find_package(Python3 COMPONENTS Interpreter)
enable_testing()
if(Python3_FOUND)
  add_test(NAME smoothreplay COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_smoothreplay.py"
           "$<TARGET_FILE:tmvs_smoothreplay>" "${CMAKE_CURRENT_BINARY_DIR}/test-out")
  set_tests_properties(smoothreplay PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1800)
endif()
