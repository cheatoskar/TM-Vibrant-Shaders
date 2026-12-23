cmake_minimum_required(VERSION 3.21)

project(tm_vibrant_shaders VERSION 2.3.1 LANGUAGES CXX RC)

# 2.3.0-dev until a release sets it (CI: -DTM_SHADERS_VERSION=<version>). maniaplanet/ and the OpenTMF plugin
# (tools/opentmf/make_manifest.py) carry the same number: tools/check_versions.py.
if(NOT DEFINED TM_SHADERS_VERSION)
  set(TM_SHADERS_VERSION "${PROJECT_VERSION}-dev")
endif()
# The Horizon Host modules count on their own (2.0 = the first module release with 1.6, 2.1 with TMVS 2.0, which was 1.7 in development, 2.2 with TMVS 2.1, 2.3 with TMVS 2.2, 2.4 with TMVS 2.3); they carry the same
# core as the standalone of TM_SHADERS_VERSION. A version's suffix (-rc.1, -dev) goes to both.
set(TMVS_MODULES_BASE_VERSION "2.4.1")
if(NOT DEFINED TMVS_MODULES_VERSION)
  set(TMVS_MODULES_VERSION "${TMVS_MODULES_BASE_VERSION}")
  string(FIND "${TM_SHADERS_VERSION}" "-" TMVS_SUFFIX_AT)
  if(TMVS_SUFFIX_AT GREATER -1)
    string(SUBSTRING "${TM_SHADERS_VERSION}" ${TMVS_SUFFIX_AT} -1 TMVS_SUFFIX)
    string(APPEND TMVS_MODULES_VERSION "${TMVS_SUFFIX}")
  endif()
endif()
message(STATUS "TM Vibrant Shaders version: ${TM_SHADERS_VERSION} (Horizon modules ${TMVS_MODULES_VERSION})")

# TrackMania Forever is 32-bit (DirectX 9)
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "TrackMania Forever is 32-bit: please configure with -A Win32.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
cmake_policy(SET CMP0091 NEW)

# Statically linked runtime (/MT) so no extra MSVC redistributable is required
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
FetchContent_Declare(
  imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG v1.91.5
)
FetchContent_MakeAvailable(imgui)
# MP3 decoder for the weather sounds (public domain / CC0, header only).
FetchContent_Declare(
  minimp3
  GIT_REPOSITORY https://github.com/lieff/minimp3.git
  GIT_TAG ea99364f61c14656440e8d77e9c233ccf3124633
)
FetchContent_MakeAvailable(minimp3)
# JPEG reader and writer for the preset pictures in the menu (public domain / MIT, header only).
FetchContent_Declare(
  stb
  GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG 2c980bb59875b0d32144a71867fbdebb2f77cd20
)
FetchContent_MakeAvailable(stb)

configure_file(src/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/tm_shaders_version.h" @ONLY)
# File version resource: also how the setup recognises its own d3d9.dll in a game folder.
string(REGEX MATCHALL "[0-9]+" TMVS_VERSION_PARTS "${TM_SHADERS_VERSION}")
list(APPEND TMVS_VERSION_PARTS 0 0 0)
list(GET TMVS_VERSION_PARTS 0 TMVS_V0)
list(GET TMVS_VERSION_PARTS 1 TMVS_V1)
list(GET TMVS_VERSION_PARTS 2 TMVS_V2)
set(TMVS_FILE_DESCRIPTION "TM Vibrant Shaders for TrackMania Forever")
set(TMVS_INTERNAL_NAME "TMVibrantShaders")
set(TMVS_ORIGINAL_FILENAME "TMVibrantShaders.dll")
configure_file(src/version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/plugin_version.rc" @ONLY)

# OpenAL Soft (LGPL 2 or later, https://openal-soft.org): the export's rendered sound (src/oalrender.h)
# loads its official 32-bit build, unmodified, as soft_oal.dll beside the mod's DLL. Downloaded once at
# configure time and checked against its hash. Shipped with it: OpenAL-Soft-LICENSE.txt (our notice from
# packaging/openal-soft-notice.txt, its COPYING and its PFFFT licence) and, as a release asset, the
# source archive of the same version (THIRD_PARTY_NOTICES.md).
set(TMVS_OPENAL_SOFT_VERSION 1.25.2)
set(TMVS_OPENAL_SOFT_DIR "${CMAKE_CURRENT_BINARY_DIR}/openal-soft")
set(TMVS_OPENAL_SOFT_DLL "${TMVS_OPENAL_SOFT_DIR}/soft_oal.dll")
set(TMVS_OPENAL_SOFT_LICENSE "${TMVS_OPENAL_SOFT_DIR}/OpenAL-Soft-LICENSE.txt")
set(TMVS_OPENAL_SOFT_SOURCE "${TMVS_OPENAL_SOFT_DIR}/openal-soft-${TMVS_OPENAL_SOFT_VERSION}.tar.bz2")
if(NOT EXISTS "${TMVS_OPENAL_SOFT_DLL}" OR NOT EXISTS "${TMVS_OPENAL_SOFT_DIR}/LICENSE-pffft")
  set(zip "${CMAKE_CURRENT_BINARY_DIR}/openal-soft-${TMVS_OPENAL_SOFT_VERSION}-bin.zip")
  file(DOWNLOAD "https://openal-soft.org/openal-binaries/openal-soft-${TMVS_OPENAL_SOFT_VERSION}-bin.zip" "${zip}"
       EXPECTED_HASH SHA256=67a0c4b800bd860c93c04f38caf8cbe4875f9c84700ac430efc451f70e265434 STATUS status)
  list(GET status 0 code)
  if(code EQUAL 0)
    file(ARCHIVE_EXTRACT INPUT "${zip}" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/openal-soft-extract"
         PATTERNS "*/bin/Win32/soft_oal.dll" "*/COPYING" "*/LICENSE-pffft")
    file(GLOB dll "${CMAKE_CURRENT_BINARY_DIR}/openal-soft-extract/*/bin/Win32/soft_oal.dll")
    file(GLOB copying "${CMAKE_CURRENT_BINARY_DIR}/openal-soft-extract/*/COPYING")
    file(GLOB pffft "${CMAKE_CURRENT_BINARY_DIR}/openal-soft-extract/*/LICENSE-pffft")
    file(MAKE_DIRECTORY "${TMVS_OPENAL_SOFT_DIR}")
    file(COPY ${dll} ${copying} ${pffft} DESTINATION "${TMVS_OPENAL_SOFT_DIR}")
  else()
    message(WARNING "OpenAL Soft not downloaded (${status}): the export records its sound in real time")
  endif()
endif()
if(NOT EXISTS "${TMVS_OPENAL_SOFT_SOURCE}")
  file(DOWNLOAD "https://openal-soft.org/openal-releases/openal-soft-${TMVS_OPENAL_SOFT_VERSION}.tar.bz2" "${TMVS_OPENAL_SOFT_SOURCE}.part"
       EXPECTED_HASH SHA256=1dbaac44e7579d5bc8847ca8db4b2e8b9fd3961041f35ee20def4958301e1089 STATUS status)
  list(GET status 0 code)
  if(code EQUAL 0)
    file(RENAME "${TMVS_OPENAL_SOFT_SOURCE}.part" "${TMVS_OPENAL_SOFT_SOURCE}")
  else()
    file(REMOVE "${TMVS_OPENAL_SOFT_SOURCE}.part")
    message(WARNING "OpenAL Soft's source not downloaded (${status}): release_zip will fail")
  endif()
endif()
# The licence file: our notice, then OpenAL Soft's own texts. Rebuilt when the notice changes.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/packaging/openal-soft-notice.txt")
if(EXISTS "${TMVS_OPENAL_SOFT_DIR}/COPYING" AND EXISTS "${TMVS_OPENAL_SOFT_DIR}/LICENSE-pffft")
  configure_file(packaging/openal-soft-notice.txt "${TMVS_OPENAL_SOFT_DIR}/notice.txt" @ONLY)
  file(READ "${TMVS_OPENAL_SOFT_DIR}/notice.txt" notice)
  file(READ "${TMVS_OPENAL_SOFT_DIR}/COPYING" copying)
  file(READ "${TMVS_OPENAL_SOFT_DIR}/LICENSE-pffft" pffft)
  # Plain \n only: file(WRITE) of some CMake builds on Windows turns it into \r\n itself.
  foreach(text notice copying pffft)
    string(REPLACE "\r" "" ${text} "${${text}}")
  endforeach()
  file(WRITE "${TMVS_OPENAL_SOFT_LICENSE}.new"
       "${notice}\n---------------------------------------------------------------------------------------------\n"
       "OpenAL Soft's COPYING\n\n${copying}\n"
       "---------------------------------------------------------------------------------------------\n"
       "OpenAL Soft's LICENSE-pffft\n\n${pffft}")
  file(COPY_FILE "${TMVS_OPENAL_SOFT_LICENSE}.new" "${TMVS_OPENAL_SOFT_LICENSE}" ONLY_IF_DIFFERENT)
  file(REMOVE "${TMVS_OPENAL_SOFT_LICENSE}.new" "${TMVS_OPENAL_SOFT_DIR}/OpenAL-Soft-COPYING.txt")
endif()

# Shaders are compiled at build time (fxc) and embedded as bytecode: no compile stall
# when the game starts. Keep this list in the same order as kEntryPoints in pipeline.cpp.
set(TMVS_SHADER "${CMAKE_CURRENT_SOURCE_DIR}/shaders/tmvs.hlsl")
set(TMVS_ENTRIES
  PS_LinearDepth PS_Prepare PS_DownsampleND PS_HeightMerge PS_HeightSplat PS_OcclusionShadow PS_BilateralBlur PS_ShadowHeight PS_Volumetric PS_GI PS_GITemporal
  PS_SkyClear PS_SkyStars PS_SkyBlackHole PS_SkyAurora PS_SkyRing PS_AuroraHalf PS_SkyAverage PS_Shelter PS_Clouds PS_Reflect PS_SpillDown PS_SpillBlur PS_Lighting PS_RainDrop PS_RainSplash PS_Spray PS_TrailPoint PS_Trail PS_SnowFlake
  PS_Focus PS_DofBlur PS_Cinematic
  PS_RayMask PS_RayBlur PS_BloomDown PS_BloomUp PS_Luminance PS_Adapt PS_Final PS_FXAA PS_TAA PS_Sharpen PS_Copy
  PS_CopyDepth PS_WaterLevel PS_Resolve PS_LightingEngine PS_SpillDownEngine PS_LightGridInit PS_LightGridSweep PS_PrepareGBuffer
  PS_LampSource PS_LampDown PS_LampUp PS_LightingGameLight PS_FsrEasu PS_FsrRcas PS_SpillTemporal
  PS_SpillSource PS_SpillSourceEngine PS_SpillDownSource
  PS_SmaaEdges PS_SmaaWeights PS_SmaaBlend
  PS_SpillSourceNeon PS_NeonGlow PS_NeonAdd PS_NeonTemporal
  PS_Accumulate PS_AccumResolve PS_ExportLuma PS_ExportChroma
  PS_ClearWater PS_WaterSplash PS_Headlights PS_AOTemporal PS_ReflectFilter
  PS_LightSurface PS_LightSurfaceEngine PS_LightSurfaceGameLight
  PS_Underwater PS_CloudsReal PS_CloudsKeep)

file(GLOB TMVS_SDK_BINS LIST_DIRECTORIES true "C:/Program Files (x86)/Windows Kits/10/bin/10.*")
list(SORT TMVS_SDK_BINS ORDER DESCENDING)
list(TRANSFORM TMVS_SDK_BINS APPEND "/x86")
find_program(TMVS_FXC fxc
  HINTS
    "$ENV{WindowsSdkVerBinPath}x86"
    "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x86"
    ${TMVS_SDK_BINS}
    "C:/Program Files (x86)/Windows Kits/10/bin/x86"
  REQUIRED)

set(TMVS_SHADER_OUT "${CMAKE_CURRENT_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${TMVS_SHADER_OUT}")
set(TMVS_SHADER_HEADERS)
set(TMVS_BYTECODE_INCLUDES "")
set(TMVS_BYTECODE_TABLE "")
foreach(entry ${TMVS_ENTRIES})
  set(out "${TMVS_SHADER_OUT}/${entry}.h")
  add_custom_command(
    OUTPUT "${out}"
    COMMAND "${TMVS_FXC}" /nologo /O3 /T ps_3_0 /E ${entry} /Vn g_${entry} /Fh "${out}" "${TMVS_SHADER}"
    # Stay below the 4096 instruction slots many drivers allow (with a little headroom).
    COMMAND "${CMAKE_COMMAND}" -DHEADER=${out} -DLIMIT=3900 -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_shader_slots.cmake"
    DEPENDS "${TMVS_SHADER}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/SMAA.hlsl" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_shader_slots.cmake"
    COMMENT "fxc ${entry}"
    VERBATIM)
  list(APPEND TMVS_SHADER_HEADERS "${out}")
  string(APPEND TMVS_BYTECODE_INCLUDES "#include \"shaders/${entry}.h\"
")
  string(APPEND TMVS_BYTECODE_TABLE "    {g_${entry}, sizeof(g_${entry})},
")
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/tmvs_bytecode.h.in"
  "#pragma once
// Generated by CMake: precompiled ps_3_0 bytecode for every pipeline pass.
#include <windows.h>
"
  "${TMVS_BYTECODE_INCLUDES}"
  "struct TmvsBytecode { const BYTE* code; size_t size; };
"
  "static const TmvsBytecode kPrecompiledShaders[] = {
${TMVS_BYTECODE_TABLE}};
")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/tmvs_bytecode.h.in" "${CMAKE_CURRENT_BINARY_DIR}/tmvs_bytecode.h" COPYONLY)

# Rendering core shared by the plugin and the offline previewer.
add_library(tmvs_core STATIC
  src/pipeline.cpp
  src/planeread.cpp
  src/readback.cpp
  src/perfcpu.cpp
  src/gfx.cpp
  src/noise.cpp
  src/evenlight.cpp
  src/framecap.cpp
  src/capwriter.cpp
  src/config.cpp
  src/keys.cpp
  src/inlinehook.cpp
  src/inifile.cpp
  src/gbx.cpp
  src/log.cpp
  src/weather.cpp
  src/image.cpp
  src/waterfx.cpp
  src/lut.cpp
  src/modpack.cpp
  src/videoencoder.cpp
  src/nvenc.cpp
  src/loopback.cpp
  src/oalsoft.cpp
  src/gbufpatch.cpp
  src/msaa.cpp
  src/shaderpatch.cpp
  src/horizon.cpp
  src/modules/modules.cpp
  ${TMVS_SHADER_HEADERS}
)
target_include_directories(tmvs_core PUBLIC src ${CMAKE_CURRENT_BINARY_DIR})
target_include_directories(tmvs_core PRIVATE ${stb_SOURCE_DIR} "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nv-codec-headers")
target_link_libraries(tmvs_core PUBLIC d3d9 d3dcompiler dxguid ole32 oleaut32)

set(TMVS_DEFINITIONS WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
set(TMVS_OPTIONS /W4 /EHsc /permissive- /utf-8)
target_compile_definitions(tmvs_core PUBLIC ${TMVS_DEFINITIONS})
target_compile_options(tmvs_core PRIVATE ${TMVS_OPTIONS})

# One version, two outputs (docs/horizon-modules.md): everything the game DLL runs is compiled once
# into tmvs_runtime, linked into
#   - TMVibrantShaders.dll, the standalone (ModLoader product, or d3d9.dll in the game folder), and
#   - tmvs-core.dll, the shared core of the four Horizon Host modules (tmvs, tmvs-capture,
#     tmvs-upscaling, tmvs-packs: small plugins that load it, src/modules/module.cpp).
# The standalone's DllMain and d3d9 exports and the core's TMVS_Core_* exports are the only differences.
add_library(tmvs_runtime OBJECT
  src/plugin.cpp
  src/casters.cpp
  src/blockorder.cpp
  src/blocklight.cpp
  src/perflog.cpp
  src/engine.cpp
  src/legacymaterials.cpp
  src/hook.cpp
  src/depth.cpp
  src/tracer.cpp
  src/capture.cpp
  src/gameshaders.cpp
  src/overlay.cpp
  src/menu.cpp
  src/thumbnails.cpp
  src/photo.cpp
  src/smoothcopy.cpp
  src/update.cpp
  src/autoquality.cpp
  src/audio.cpp
  src/proxy.cpp
  src/videofile.cpp
  src/soundcapture.cpp
  src/oalrender.cpp
  src/modules/hostbridge.cpp

  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_dx9.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
)
target_link_libraries(tmvs_runtime PUBLIC tmvs_core)
target_include_directories(tmvs_runtime PRIVATE ${imgui_SOURCE_DIR} ${minimp3_SOURCE_DIR} third_party/horizon)
target_compile_options(tmvs_runtime PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/EHsc /permissive- /utf-8>)

add_library(tm_vibrant_shaders SHARED
  src/dllmain.cpp
  src/exports.def
  "${CMAKE_CURRENT_BINARY_DIR}/plugin_version.rc"
  sounds/sounds.rc
  thumbnails/thumbnails.rc
  third_party/fonts/fonts.rc)
target_link_libraries(tm_vibrant_shaders PRIVATE tmvs_runtime tmvs_core winmm shell32 winhttp)
if(EXISTS "${TMVS_OPENAL_SOFT_DLL}")
  add_custom_command(TARGET tm_vibrant_shaders POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TMVS_OPENAL_SOFT_DLL}" $<TARGET_FILE_DIR:tm_vibrant_shaders>
    VERBATIM)
endif()

# The 2006-engine dev.ini key (LegacyCensus) never acts on another game: the dev.ini is
# shared with Forever's TMVS. tools/check_legacy_dev_keys.py runs with every build and fails it on a
# use of those flags outside the 2006-engine-only code.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  set(TMVS_DEVKEYS_STAMP "${CMAKE_CURRENT_BINARY_DIR}/check_legacy_dev_keys.stamp")
  file(GLOB_RECURSE TMVS_DEVKEYS_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
  add_custom_command(
    OUTPUT "${TMVS_DEVKEYS_STAMP}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_legacy_dev_keys.py"
    COMMAND "${CMAKE_COMMAND}" -E touch "${TMVS_DEVKEYS_STAMP}"
    DEPENDS ${TMVS_DEVKEYS_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_legacy_dev_keys.py"
    COMMENT "check_legacy_dev_keys"
    VERBATIM)
  add_custom_target(check_legacy_dev_keys ALL DEPENDS "${TMVS_DEVKEYS_STAMP}")
  add_dependencies(tm_vibrant_shaders check_legacy_dev_keys)
  # Every D3DPOOL_DEFAULT member of the pipeline and every MSAA target is released before a device Reset (one left alive
  # made every switch to fullscreen hang).
  set(TMVS_RESET_STAMP "${CMAKE_CURRENT_BINARY_DIR}/check_reset_release.stamp")
  add_custom_command(
    OUTPUT "${TMVS_RESET_STAMP}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_reset_release.py"
    COMMAND "${CMAKE_COMMAND}" -E touch "${TMVS_RESET_STAMP}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/pipeline.h" "${CMAKE_CURRENT_SOURCE_DIR}/src/pipeline.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/msaa.h" "${CMAKE_CURRENT_SOURCE_DIR}/src/msaa.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/hook.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_reset_release.py"
    COMMENT "check_reset_release"
    VERBATIM)
  add_custom_target(check_reset_release ALL DEPENDS "${TMVS_RESET_STAMP}")
  add_dependencies(tm_vibrant_shaders check_reset_release)
  # A scissored pass never binds its target again (SetRenderTarget resets the rect): the copy of the map editor's
  # corner camera covered the whole screen with black.
  set(TMVS_SCISSOR_STAMP "${CMAKE_CURRENT_BINARY_DIR}/check_scissor_order.stamp")
  add_custom_command(
    OUTPUT "${TMVS_SCISSOR_STAMP}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_scissor_order.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/pipeline.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin.cpp"
    COMMAND "${CMAKE_COMMAND}" -E touch "${TMVS_SCISSOR_STAMP}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/pipeline.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_scissor_order.py"
    COMMENT "check_scissor_order"
    VERBATIM)
  add_custom_target(check_scissor_order ALL DEPENDS "${TMVS_SCISSOR_STAMP}")
  add_dependencies(tm_vibrant_shaders check_scissor_order)
else()
  message(WARNING "Python 3 not found: tools/check_legacy_dev_keys.py does not run with the build")
endif()

# Instant replay clips (src/clips, see clips.h): built into TM Vibrant Shaders and into the standalone
# TM Clips (TMClips.dll, below). Its two NV12 passes are compiled at build time like the pipeline's.
set(TMCLIPS_VERSION "0.1.0")
set(TMCLIPS_SHADER "${CMAKE_CURRENT_SOURCE_DIR}/shaders/clips.hlsl")
set(TMCLIPS_SHADER_HEADERS)
foreach(entry PS_ClipLuma PS_ClipChroma)
  set(out "${TMVS_SHADER_OUT}/${entry}.h")
  add_custom_command(
    OUTPUT "${out}"
    COMMAND "${TMVS_FXC}" /nologo /O3 /T ps_3_0 /E ${entry} /Vn g_${entry} /Fh "${out}" "${TMCLIPS_SHADER}"
    DEPENDS "${TMCLIPS_SHADER}"
    COMMENT "fxc ${entry}"
    VERBATIM)
  list(APPEND TMCLIPS_SHADER_HEADERS "${out}")
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/clips_shaders.h.in"
  "#pragma once\n#include <windows.h>\n#include \"shaders/PS_ClipLuma.h\"\n#include \"shaders/PS_ClipChroma.h\"\n")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/clips_shaders.h.in" "${CMAKE_CURRENT_BINARY_DIR}/clips_shaders.h" COPYONLY)
add_library(tmvs_clips STATIC
  src/clips/settings.cpp
  src/clips/race.cpp
  src/clips/ring.cpp
  src/clips/encoder.cpp
  src/clips/mftencoder.cpp
  src/clips/recorder.cpp
  src/clips/grabber.cpp
  src/clips/clips.cpp
  ${TMCLIPS_SHADER_HEADERS})
target_include_directories(tmvs_clips PRIVATE ${imgui_SOURCE_DIR})
target_link_libraries(tmvs_clips PUBLIC tmvs_core)
target_compile_options(tmvs_clips PRIVATE ${TMVS_OPTIONS})
target_link_libraries(tmvs_runtime PUBLIC tmvs_clips)
target_link_libraries(tm_vibrant_shaders PRIVATE tmvs_clips)

# TM Clips, the standalone mod for the ModLoader (TMClips.dll): the clips with a Present hook and a
# small window of its own; idle when TM Vibrant Shaders runs in the same game.
string(REGEX MATCHALL "[0-9]+" TMCLIPS_VERSION_PARTS "${TMCLIPS_VERSION}")
list(GET TMCLIPS_VERSION_PARTS 0 TMCLIPS_V0)
list(GET TMCLIPS_VERSION_PARTS 1 TMCLIPS_V1)
list(GET TMCLIPS_VERSION_PARTS 2 TMCLIPS_V2)
configure_file(src/clips/standalone/version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/clips_version.rc" @ONLY)
add_library(tm_clips SHARED
  src/clips/standalone/standalone.cpp
  "${CMAKE_CURRENT_BINARY_DIR}/clips_version.rc"
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_dx9.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp)
target_include_directories(tm_clips PRIVATE ${imgui_SOURCE_DIR})
target_compile_definitions(tm_clips PRIVATE TMCLIPS_VERSION="${TMCLIPS_VERSION}")
target_compile_options(tm_clips PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/EHsc /permissive- /utf-8>)
target_link_libraries(tm_clips PRIVATE tmvs_clips tmvs_core shell32)
set_target_properties(tm_clips PROPERTIES OUTPUT_NAME "TMClips" PREFIX "")

# Clips test: the run tracker, the buffer's cuts, the encoders (NVENC, Media Foundation) and the MP4
# of a synthetic run with a tone; --device: the NV12 passes on a D3D9 device (development tool).
add_executable(tmvs_clipstest tools/clipstest.cpp)
target_link_libraries(tmvs_clipstest PRIVATE tmvs_clips tmvs_core winmm)
target_compile_options(tmvs_clipstest PRIVATE ${TMVS_OPTIONS})

# Clips bench: the frame rate a GPU-bound D3D9 "game" frame keeps with and without the clips
# (development tool, tools/clipsbench.cpp).
add_executable(tmvs_clipsbench tools/clipsbench.cpp)
target_link_libraries(tmvs_clipsbench PRIVATE tmvs_clips tmvs_core winmm)
target_compile_options(tmvs_clipsbench PRIVATE ${TMVS_OPTIONS})

# The standalone's ModLoader folder: cmake --build build --config Release --target clips_zip
#   dist/TM-Clips.zip: TM Clips/description.yaml, TM Clips/<version>/description.yaml + TMClips.dll, README.txt
set(TMCLIPS_STAGE "${CMAKE_CURRENT_BINARY_DIR}/package-clips")
set(TMCLIPS_STAGE_PRODUCT "${TMCLIPS_STAGE}/TM Clips")
add_custom_target(clips_zip
  COMMAND ${CMAKE_COMMAND} -E rm -rf "${TMCLIPS_STAGE}"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${TMCLIPS_STAGE_PRODUCT}/${TMCLIPS_VERSION}" "${CMAKE_CURRENT_SOURCE_DIR}/dist"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/packaging/clips/description.yaml" "${TMCLIPS_STAGE_PRODUCT}/description.yaml"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/packaging/clips/version.yaml" "${TMCLIPS_STAGE_PRODUCT}/${TMCLIPS_VERSION}/description.yaml"
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:tm_clips> "${TMCLIPS_STAGE_PRODUCT}/${TMCLIPS_VERSION}/"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/packaging/clips/README.txt" "${TMCLIPS_STAGE}/README.txt"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" "${TMCLIPS_STAGE}/LICENSE.txt"
  COMMAND ${CMAKE_COMMAND} -E chdir "${TMCLIPS_STAGE}"
          ${CMAKE_COMMAND} -E tar cf "${CMAKE_CURRENT_SOURCE_DIR}/dist/TM-Clips.zip" --format=zip "TM Clips" "README.txt" "LICENSE.txt"
  DEPENDS tm_clips
  COMMENT "Packaging dist/TM-Clips.zip"
  VERBATIM)

# The Misc page's tools (src/misc, see its README.md): the minimap, split times against your best and
# a replay, finish effects. OFF removes them all: no page, no overlays, no downloads.
option(TMVS_MISC_TOOLS "Build the Misc page (minimap, split times, finish effects)" ON)
if(TMVS_MISC_TOOLS)
  target_sources(tmvs_runtime PRIVATE
    src/misc/misc.cpp
    src/misc/mapview.cpp
    src/misc/splits.cpp
    src/misc/replay.cpp
    src/misc/tmx.cpp
    src/misc/confetti.cpp
    src/misc/topview.cpp
    src/misc/blockmesh.cpp)
  target_compile_definitions(tmvs_runtime PRIVATE TMVS_MISC_TOOLS=1)
endif()
target_include_directories(tm_vibrant_shaders PRIVATE ${imgui_SOURCE_DIR} ${minimp3_SOURCE_DIR})
target_compile_options(tm_vibrant_shaders PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/EHsc /permissive- /utf-8>)

set_target_properties(tm_vibrant_shaders PROPERTIES
  OUTPUT_NAME "TMVibrantShaders"
  PREFIX ""
)

# --- Horizon Host modules (docs/horizon-modules.md) --------------------------------------------
# tmvs-core.dll: the same runtime, its TMVS_Core_* exports instead of the d3d9 ones.
set(TMVS_FILE_DESCRIPTION "TM Vibrant Shaders core for Horizon Host")
set(TMVS_INTERNAL_NAME "tmvs-core")
set(TMVS_ORIGINAL_FILENAME "tmvs-core.dll")
configure_file(src/version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/core_version.rc" @ONLY)
add_library(tmvs_core_module SHARED
  src/modules/coreexports.cpp
  "${CMAKE_CURRENT_BINARY_DIR}/core_version.rc"
  sounds/sounds.rc
  thumbnails/thumbnails.rc
  third_party/fonts/fonts.rc)
target_link_libraries(tmvs_core_module PRIVATE tmvs_runtime tmvs_clips tmvs_core winmm shell32 winhttp)
target_include_directories(tmvs_core_module PRIVATE third_party/horizon)
target_compile_options(tmvs_core_module PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /EHsc /permissive- /utf-8>)
set_target_properties(tmvs_core_module PROPERTIES OUTPUT_NAME "tmvs-core" PREFIX "")
# A map file next to it: a crash address from Horizon's log (tmvs-core.dll+0x...) can be looked up.
target_link_options(tmvs_core_module PRIVATE "/MAP:$<TARGET_FILE_DIR:tmvs_core_module>/tmvs-core.map")

# The four plugins Horizon loads (horizon\plugins\<id>\<id>.dll): no code of their own, they load
# tmvs-core.dll and attach. packaging/horizon/<id>/ has each one's plugin.json and icon.png.
set(TMVS_MODULE_IDS tmvs tmvs-capture tmvs-upscaling tmvs-packs)
set(TMVS_MODULE_TARGETS)
set(TMVS_MODULE_INDEX 0)
foreach(id ${TMVS_MODULE_IDS})
  string(REPLACE "-" "_" target "tmvs_module_${id}")
  set(TMVS_FILE_DESCRIPTION "TM Vibrant Shaders module ${id} for Horizon Host")
  set(TMVS_INTERNAL_NAME "${id}")
  set(TMVS_ORIGINAL_FILENAME "${id}.dll")
  # The module DLLs carry the modules' version (the core keeps the standalone's).
  set(TMVS_SAVED_VERSION "${TM_SHADERS_VERSION}")
  set(TMVS_SAVED_PARTS ${TMVS_V0} ${TMVS_V1} ${TMVS_V2})
  set(TM_SHADERS_VERSION "${TMVS_MODULES_VERSION}")
  string(REGEX MATCHALL "[0-9]+" TMVS_MODULE_PARTS "${TMVS_MODULES_VERSION}")
  list(GET TMVS_MODULE_PARTS 0 TMVS_V0)
  list(GET TMVS_MODULE_PARTS 1 TMVS_V1)
  list(GET TMVS_MODULE_PARTS 2 TMVS_V2)
  configure_file(src/version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/${id}_version.rc" @ONLY)
  set(TM_SHADERS_VERSION "${TMVS_SAVED_VERSION}")
  list(GET TMVS_SAVED_PARTS 0 TMVS_V0)
  list(GET TMVS_SAVED_PARTS 1 TMVS_V1)
  list(GET TMVS_SAVED_PARTS 2 TMVS_V2)
  add_library(${target} SHARED src/modules/module.cpp "${CMAKE_CURRENT_BINARY_DIR}/${id}_version.rc")
  target_include_directories(${target} PRIVATE third_party/horizon ${CMAKE_CURRENT_BINARY_DIR})
  target_compile_definitions(${target} PRIVATE TMVS_MODULE_INDEX=${TMVS_MODULE_INDEX} ${TMVS_DEFINITIONS})
  target_compile_options(${target} PRIVATE ${TMVS_OPTIONS})
  set_target_properties(${target} PROPERTIES OUTPUT_NAME "${id}" PREFIX "")
  list(APPEND TMVS_MODULE_TARGETS ${target})
  math(EXPR TMVS_MODULE_INDEX "${TMVS_MODULE_INDEX} + 1")
endforeach()
add_custom_target(tmvs_modules DEPENDS tmvs_core_module ${TMVS_MODULE_TARGETS})
foreach(id ${TMVS_MODULE_IDS})
  configure_file(packaging/horizon/${id}/plugin.json.in "${CMAKE_CURRENT_BINARY_DIR}/horizon/${id}/plugin.json" @ONLY NEWLINE_STYLE UNIX)
endforeach()

# The Horizon modules' zip: cmake --build build --config Release --target horizon_zip (release_zip makes it too)
#   dist/TMVS-<version>-horizon.zip
#     tmvs/            tmvs.dll, tmvs-core.dll (the shared core), plugin.json, icon.png, soft_oal.dll, OpenAL-Soft-LICENSE.txt
#     tmvs-capture/    tmvs-capture.dll, plugin.json, icon.png
#     tmvs-upscaling/  ...
#     tmvs-packs/      ...
#     README.txt, LICENSE.txt, THIRD_PARTY_NOTICES.txt
# The folders go into Horizon's plugins folder (packaging/horizon/README.txt), or into horizon-host's
# extra-plugins\ to ship inside Horizon's own zips.
set(TMVS_HORIZON_STAGE "${CMAKE_CURRENT_BINARY_DIR}/package-horizon")
set(TMVS_HORIZON_ZIP "TMVS-${TMVS_MODULES_VERSION}-horizon.zip")
set(TMVS_HORIZON_COMMANDS
  COMMAND ${CMAKE_COMMAND} -E rm -rf "${TMVS_HORIZON_STAGE}"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/dist")
foreach(id ${TMVS_MODULE_IDS})
  string(REPLACE "-" "_" target "tmvs_module_${id}")
  list(APPEND TMVS_HORIZON_COMMANDS
    COMMAND ${CMAKE_COMMAND} -E make_directory "${TMVS_HORIZON_STAGE}/${id}"
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:${target}> "${TMVS_HORIZON_STAGE}/${id}/"
    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_BINARY_DIR}/horizon/${id}/plugin.json" "${TMVS_HORIZON_STAGE}/${id}/plugin.json"
    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/packaging/horizon/${id}/icon.png" "${TMVS_HORIZON_STAGE}/${id}/icon.png")
endforeach()
list(APPEND TMVS_HORIZON_COMMANDS
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:tmvs_core_module> "${TMVS_HORIZON_STAGE}/tmvs/"
  COMMAND ${CMAKE_COMMAND} -E copy "${TMVS_OPENAL_SOFT_DLL}" "${TMVS_HORIZON_STAGE}/tmvs/"
  COMMAND ${CMAKE_COMMAND} -E copy "${TMVS_OPENAL_SOFT_LICENSE}" "${TMVS_HORIZON_STAGE}/tmvs/"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/packaging/horizon/README.txt" "${TMVS_HORIZON_STAGE}/README.txt"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" "${TMVS_HORIZON_STAGE}/LICENSE.txt"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" "${TMVS_HORIZON_STAGE}/THIRD_PARTY_NOTICES.txt"
  COMMAND ${CMAKE_COMMAND} -E chdir "${TMVS_HORIZON_STAGE}"
          ${CMAKE_COMMAND} -E tar cf "${CMAKE_CURRENT_SOURCE_DIR}/dist/${TMVS_HORIZON_ZIP}" --format=zip
          ${TMVS_MODULE_IDS} "README.txt" "LICENSE.txt" "THIRD_PARTY_NOTICES.txt")
add_custom_target(horizon_zip ${TMVS_HORIZON_COMMANDS}
  DEPENDS tmvs_modules
  COMMENT "Packaging dist/${TMVS_HORIZON_ZIP}"
  VERBATIM)

# Offline previewer: runs the pipeline on recorded .tmcap frames (development tool).
add_executable(tmvs_preview tools/preview.cpp src/audio.cpp "${CMAKE_CURRENT_SOURCE_DIR}/sounds/sounds.rc")
target_link_libraries(tmvs_preview PRIVATE tmvs_core winmm)
target_include_directories(tmvs_preview PRIVATE ${minimp3_SOURCE_DIR})
# The sound files are found next to sounds.rc.
set_property(SOURCE sounds/sounds.rc APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/sounds")
file(GLOB TMVS_SOUND_FILES "${CMAKE_CURRENT_SOURCE_DIR}/sounds/*.mp3")
set_source_files_properties(sounds/sounds.rc PROPERTIES OBJECT_DEPENDS "${TMVS_SOUND_FILES}")
# The preset pictures (tools/make-thumbnails.ps1), found next to thumbnails.rc, and the menu's icon.
set_property(SOURCE thumbnails/thumbnails.rc APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/thumbnails"
  "${CMAKE_CURRENT_SOURCE_DIR}/packaging/icons")
file(GLOB TMVS_THUMBNAIL_FILES "${CMAKE_CURRENT_SOURCE_DIR}/thumbnails/*.jpg" "${CMAKE_CURRENT_SOURCE_DIR}/packaging/icons/icon_a_64.png")
set_source_files_properties(thumbnails/thumbnails.rc PROPERTIES OBJECT_DEPENDS "${TMVS_THUMBNAIL_FILES}")
target_compile_options(tmvs_preview PRIVATE ${TMVS_OPTIONS})

# MP4 writer test: synthetic frames and sound through Media Foundation (development tool).
add_executable(tmvs_mp4test tools/mp4test.cpp)
target_link_libraries(tmvs_mp4test PRIVATE tmvs_core)
target_compile_options(tmvs_mp4test PRIVATE ${TMVS_OPTIONS})

# Encoder benchmark: a reference video through every encoder variant, scored with VMAF
# (development tool; needs ffmpeg with libvmaf).
add_executable(tmvs_encbench tools/encbench.cpp)
target_link_libraries(tmvs_encbench PRIVATE tmvs_core)
target_compile_options(tmvs_encbench PRIVATE ${TMVS_OPTIONS})

# Loopback test: a tone played and recorded back from this process's own output, as the video
# export's sound pass does (development tool).
add_executable(tmvs_loopbacktest tools/loopbacktest.cpp)
target_link_libraries(tmvs_loopbacktest PRIVATE tmvs_core winmm)
target_compile_options(tmvs_loopbacktest PRIVATE ${TMVS_OPTIONS})

# Rendered export sound test: OpenAL Soft's loopback device on the video's clock, nothing audible
# (development tool; soft_oal.dll beside it or as its argument).
add_executable(tmvs_oalrendertest tools/oalrendertest.cpp)
target_link_libraries(tmvs_oalrendertest PRIVATE tmvs_core)
target_compile_options(tmvs_oalrendertest PRIVATE ${TMVS_OPTIONS})

# Hotkey table test: key names round-trip, conflicts, the ini (development tool).
add_executable(tmvs_keystest tools/keystest.cpp)
target_link_libraries(tmvs_keystest PRIVATE tmvs_core)
target_compile_options(tmvs_keystest PRIVATE ${TMVS_OPTIONS})

# Inline hooker test: instruction lengths, chaining onto another hook's jump, removal (development tool).
add_executable(tmvs_inlinehooktest tools/inlinehooktest.cpp)
target_link_libraries(tmvs_inlinehooktest PRIVATE tmvs_core)
target_compile_options(tmvs_inlinehooktest PRIVATE ${TMVS_OPTIONS})

# Device chain test: our Present and Reset stay in the chain with Horizon Host and RivaTuner in either order,
# put back into the method table when the jump on their code is cut out (src/devicechain.h; development tool).
add_executable(tmvs_devicechaintest tools/devicechaintest.cpp)
target_link_libraries(tmvs_devicechaintest PRIVATE tmvs_core)
target_compile_options(tmvs_devicechaintest PRIVATE ${TMVS_OPTIONS})

# Horizon Host handshake test: finding the host late, the old host without exports, the UI state and the
# capture calls, against a fake host.dll (and an old HorizonHost.dll) built next to it (development tool).
# --real <host.dll>: against horizon-host's own build.
add_library(tmvs_fakehorizonhost SHARED tools/fakehorizonhost.cpp)
set_target_properties(tmvs_fakehorizonhost PROPERTIES OUTPUT_NAME "host" PREFIX "")
target_compile_options(tmvs_fakehorizonhost PRIVATE ${TMVS_OPTIONS})
add_library(tmvs_fakehorizonhost_old SHARED tools/fakehorizonhost.cpp)
set_target_properties(tmvs_fakehorizonhost_old PROPERTIES OUTPUT_NAME "HorizonHost" PREFIX "")
target_compile_definitions(tmvs_fakehorizonhost_old PRIVATE FAKE_HORIZON_OLD)
target_compile_options(tmvs_fakehorizonhost_old PRIVATE ${TMVS_OPTIONS})
add_executable(tmvs_horizontest tools/horizontest.cpp)
target_link_libraries(tmvs_horizontest PRIVATE tmvs_core)
target_compile_options(tmvs_horizontest PRIVATE ${TMVS_OPTIONS})
add_dependencies(tmvs_horizontest tmvs_fakehorizonhost tmvs_fakehorizonhost_old)

# Menu preview: the F8 menu rendered outside the game into PNGs, every page at a screen size (the menu's
# scale follows the height), on a hidden window's device (development tool).
add_executable(tmvs_menupreview tools/menupreview.cpp src/menu.cpp src/update.cpp third_party/fonts/fonts.rc
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_dx9.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp)
target_include_directories(tmvs_menupreview PRIVATE ${imgui_SOURCE_DIR})
target_link_libraries(tmvs_menupreview PRIVATE tmvs_clips tmvs_core winhttp shell32)
# The menu and ImGui as the plugin builds them; the tool itself at /W4.
target_compile_options(tmvs_menupreview PRIVATE /EHsc /permissive- /utf-8)
set_source_files_properties(tools/menupreview.cpp PROPERTIES COMPILE_OPTIONS /W4)
option(TMVS_MISC_TOOLS_PREVIEW "Build the menu preview with the Misc page windows (--overlay)" ON)
# --overlay: the Misc page's windows (src/misc) drawn offscreen too; what needs the game is stood in for by
# tools/overlaypreview_stubs.cpp.
if(TMVS_MISC_TOOLS_PREVIEW)
  target_sources(tmvs_menupreview PRIVATE src/misc/misc.cpp src/misc/mapview.cpp src/misc/splits.cpp src/misc/replay.cpp tools/overlaypreview_stubs.cpp)
  set_source_files_properties(src/misc/misc.cpp src/misc/mapview.cpp src/misc/splits.cpp src/misc/replay.cpp tools/overlaypreview_stubs.cpp
    PROPERTIES COMPILE_DEFINITIONS TMVS_MISC_TOOLS=1)
  target_compile_definitions(tmvs_menupreview PRIVATE TMVS_OVERLAY_PREVIEW=1)
endif()

# settings.ini writer test: the same bytes as WritePrivateProfileString, in one write (development tool).
add_executable(tmvs_initest tools/initest.cpp)
target_link_libraries(tmvs_initest PRIVATE tmvs_core)
target_compile_options(tmvs_initest PRIVATE ${TMVS_OPTIONS})

# Auto quality test: the grace after a map start, a hitch and a pause (development tool).
add_executable(tmvs_aqtest tools/aqtest.cpp src/autoquality.cpp)
target_link_libraries(tmvs_aqtest PRIVATE tmvs_core)
target_compile_options(tmvs_aqtest PRIVATE ${TMVS_OPTIONS})

# Main camera test: Sunrise's view into a texture is not the main camera, the pipeline keeps one size
# (src/maincamera.h; development tool).
add_executable(tmvs_maincameratest tools/maincameratest.cpp)
target_include_directories(tmvs_maincameratest PRIVATE src)
target_compile_options(tmvs_maincameratest PRIVATE ${TMVS_OPTIONS})

# LegacyMaterials test: the 2006-engine games' materials told by their textures (the table from their
# Material.Gbx files, src/legacymaterials_table.inc) and the per-shader cache (development tool).
add_executable(tmvs_legacymaterialstest tools/legacymaterialstest.cpp src/legacymaterials.cpp)
target_include_directories(tmvs_legacymaterialstest PRIVATE src)
target_compile_options(tmvs_legacymaterialstest PRIVATE ${TMVS_OPTIONS})

# Booster pad rule test (src/selflit.h): which materials keep the game's own light, from the names in my captures
# (development tool).
add_executable(tmvs_selflittest tools/selflittest.cpp)
target_include_directories(tmvs_selflittest PRIVATE src)
target_compile_options(tmvs_selflittest PRIVATE ${TMVS_OPTIONS})

# Sharp water mirror rules (src/mirrorms.h): which resolve is the game's multisampled mirror camera, its viewport in
# the bigger target, the mirror's mip chain kept after F7 (development tool).
add_executable(tmvs_mirrormstest tools/mirrormstest.cpp)
target_include_directories(tmvs_mirrormstest PRIVATE src)
target_compile_options(tmvs_mirrormstest PRIVATE ${TMVS_OPTIONS})

# Auto photo mode test: never on a server, yes in the replay editor, a solo race and a replay (src/photoauto.h;
# development tool).
add_executable(tmvs_photoautotest tools/photoautotest.cpp)
target_include_directories(tmvs_photoautotest PRIVATE src)
target_compile_options(tmvs_photoautotest PRIVATE ${TMVS_OPTIONS})

# BlockDetail on the older games: levels from a fixed base, the game's rewrites never taken as it (src/blockdetail.h).
add_executable(tmvs_blockdetailtest tools/blockdetailtest.cpp)
target_include_directories(tmvs_blockdetailtest PRIVATE src)
target_compile_options(tmvs_blockdetailtest PRIVATE ${TMVS_OPTIONS})

# GrassReach: the grass mips' far distances times the reach, the game's back exactly (src/grassreach.h).
add_executable(tmvs_grassreachtest tools/grassreachtest.cpp)
target_include_directories(tmvs_grassreachtest PRIVATE src)
target_compile_options(tmvs_grassreachtest PRIVATE ${TMVS_OPTIONS})

# The end the video export gets for an endless clip ("Keep playing"; src/clipend.h).
add_executable(tmvs_clipendtest tools/clipendtest.cpp)
target_include_directories(tmvs_clipendtest PRIVATE src)
target_compile_options(tmvs_clipendtest PRIVATE ${TMVS_OPTIONS})

# The minimap's rules without a game: block kinds (no waypoint block told apart from its road), block names, and
# on the older games never on screen while a car is driven (src/misc/minimapblocks.h).
add_executable(tmvs_minimaptest tools/minimaptest.cpp)
target_include_directories(tmvs_minimaptest PRIVATE src)
target_compile_options(tmvs_minimaptest PRIVATE ${TMVS_OPTIONS})

# Share code test: every preset round-trips, garbage is refused, the clipboard (development tool).
add_executable(tmvs_sharetest tools/sharetest.cpp)
target_link_libraries(tmvs_sharetest PRIVATE tmvs_core)
target_compile_options(tmvs_sharetest PRIVATE ${TMVS_OPTIONS})

# Presets per map type against Discard, Reset preset, hand picks and share codes (development tool).
add_executable(tmvs_moodpicktest tools/moodpicktest.cpp)
target_link_libraries(tmvs_moodpicktest PRIVATE tmvs_core)
target_compile_options(tmvs_moodpicktest PRIVATE ${TMVS_OPTIONS})

# The split times' best run with a made-up race: which runs are saved, and how (development tool).
if(TMVS_MISC_TOOLS)
  add_executable(tmvs_splitstest tools/splitstest.cpp src/misc/replay.cpp
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp)
  target_include_directories(tmvs_splitstest PRIVATE src ${imgui_SOURCE_DIR})
  target_compile_definitions(tmvs_splitstest PRIVATE TMVS_MISC_TOOLS=1)
  target_link_libraries(tmvs_splitstest PRIVATE tmvs_core)
  target_compile_options(tmvs_splitstest PRIVATE /EHsc /permissive- /utf-8)
  set_source_files_properties(tools/splitstest.cpp PROPERTIES COMPILE_OPTIONS /W4)
endif()

# Intensity test (TMVS 2.0): Extreme is each preset as tuned, High the same without the space skies,
# Medium and Low only toward neutral (development tool).
add_executable(tmvs_intensitytest tools/intensitytest.cpp)
target_link_libraries(tmvs_intensitytest PRIVATE tmvs_core)
target_compile_options(tmvs_intensitytest PRIVATE ${TMVS_OPTIONS})

# Even block light: the rule on made-up lightmaps, and the realistic clouds' share of the sun (development tool).
add_executable(tmvs_evenlighttest tools/evenlighttest.cpp)
target_link_libraries(tmvs_evenlighttest PRIVATE tmvs_core)
target_compile_options(tmvs_evenlighttest PRIVATE ${TMVS_OPTIONS})

# Preset dump: every built-in preset at every Intensity level as CSV, for the OpenTMF shader pack's looks
# (tools/opentmf/make_looks.py; development tool).
add_executable(tmvs_presetdump tools/presetdump.cpp)
target_link_libraries(tmvs_presetdump PRIVATE tmvs_core)
target_compile_options(tmvs_presetdump PRIVATE ${TMVS_OPTIONS})

# Resource pack test: DDS decoder, zip reader, choice per mood; reads your packs' pictures (development tool).
add_executable(tmvs_packtest tools/packtest.cpp)
target_link_libraries(tmvs_packtest PRIVATE tmvs_core)
target_compile_options(tmvs_packtest PRIVATE ${TMVS_OPTIONS})

# Replay reader test: LZO1X, the GBX header and the ghost's checkpoint times, on your replays in
# Documents\TrackMania\Tracks\Replays (development tool; the Misc page's split times read them).
add_executable(tmvs_replaytest tools/replaytest.cpp src/misc/replay.cpp)
target_link_libraries(tmvs_replaytest PRIVATE tmvs_core shell32)
target_compile_options(tmvs_replaytest PRIVATE ${TMVS_OPTIONS})

# 100 Hz replay copies (src/misc/smoothghost.cpp; the copies themselves come from tools/smoothreplay, a
# 64-bit project of its own): the file's streams, the sample encodings and a copy of a replay made in the test.
add_executable(tmvs_smoothtest tools/smoothtest.cpp src/misc/smoothghost.cpp src/misc/replay.cpp)
target_link_libraries(tmvs_smoothtest PRIVATE tmvs_core)
target_compile_options(tmvs_smoothtest PRIVATE ${TMVS_OPTIONS})

# The minimap's picture from above (misc/topview.cpp) on a plain D3D9 device: two quads drawn like the
# game's blocks land at their place, the higher over the lower, and the device state comes back (development tool).
if(TMVS_MISC_TOOLS)
  add_executable(tmvs_topviewtest tools/topviewtest.cpp src/misc/topview.cpp src/casters.cpp)
  target_include_directories(tmvs_topviewtest PRIVATE ${imgui_SOURCE_DIR})
  target_link_libraries(tmvs_topviewtest PRIVATE tmvs_core)
  target_compile_options(tmvs_topviewtest PRIVATE ${TMVS_OPTIONS})
endif()

# Video export read-back test: the frames come out once each and in order, with repeats, flushes
# and a device reset in between, on a plain D3D9 device (development tool).
add_executable(tmvs_planereadtest tools/planereadtest.cpp)
target_link_libraries(tmvs_planereadtest PRIVATE tmvs_core)
target_compile_options(tmvs_planereadtest PRIVATE ${TMVS_OPTIONS})

# AsyncReadback test: render targets read back without stalling, each copy the colour it had when it
# was queued, with size changes, dropped copies and a device reset in between (development tool).
add_executable(tmvs_readbacktest tools/readbacktest.cpp)
target_link_libraries(tmvs_readbacktest PRIVATE tmvs_core)
target_compile_options(tmvs_readbacktest PRIVATE ${TMVS_OPTIONS})

# Perf line test: the game thread's CPU split (perfcpu.h) from synthetic frame timelines (development tool).
add_executable(tmvs_perfcputest tools/perfcputest.cpp)
target_link_libraries(tmvs_perfcputest PRIVATE tmvs_core)
target_compile_options(tmvs_perfcputest PRIVATE ${TMVS_OPTIONS})

# GameGBuffer test: the game's dumped pixel shaders through the compile patch with the game's own
# compiler, and (--device) drawn next to the game's on a D3D9 device (development tool).
add_executable(tmvs_gbuftest tools/gbuftest.cpp)
target_link_libraries(tmvs_gbuftest PRIVATE tmvs_core)
target_compile_options(tmvs_gbuftest PRIVATE ${TMVS_OPTIONS})

# CasterShadows CPU test: a synthetic track through casters::recordDraw, the recording's cost per
# draw (development tool).
add_executable(tmvs_castertest tools/castertest.cpp src/casters.cpp)
target_link_libraries(tmvs_castertest PRIVATE tmvs_core)
target_compile_options(tmvs_castertest PRIVATE ${TMVS_OPTIONS})

# Capture writer test: the F12 capture's writer thread, its order, files complete or not at all, and the
# formats byte for byte as before (--device: the screenshot from a real D3D9 surface) (development tool).
add_executable(tmvs_capwritertest tools/capwritertest.cpp src/capture.cpp)
target_link_libraries(tmvs_capwritertest PRIVATE tmvs_core)
target_compile_options(tmvs_capwritertest PRIVATE ${TMVS_OPTIONS})

# MSAA test (src/msaa.h) on the real graphics card: the readable depth and stencil bit for bit as without
# MSAA, soft edges in the resolve, the state kept around each depth copy; --bench: the cost at 2560x1440.
add_executable(tmvs_msaatest tools/msaatest.cpp)
target_link_libraries(tmvs_msaatest PRIVATE tmvs_core)
target_compile_options(tmvs_msaatest PRIVATE ${TMVS_OPTIONS})

# Shader patch test (src/shaderpatch.h) on the real graphics card: the older games' block shaders with their colour
# output cut at white (the Road highlight fix) are accepted by CreatePixelShader and cut at 1 when drawn.
add_executable(tmvs_shaderpatchtest tools/shaderpatchtest.cpp)
target_link_libraries(tmvs_shaderpatchtest PRIVATE tmvs_core)
target_compile_options(tmvs_shaderpatchtest PRIVATE ${TMVS_OPTIONS})

# --- TMVS 2.0 tests ------------------------------------------------------------------------------
# Module test: the four plugins and tmvs-core.dll loaded by a fake Horizon Host on a D3D9 device in a
# hidden window, one child process per scenario (load/unload, panels, hotkeys, settings, Reset, Capture
# without TMVS, exclusivity with the standalone DLL). Writes only under its own folder (development tool).
add_executable(tmvs_moduletest tools/moduletest.cpp
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp)
target_include_directories(tmvs_moduletest PRIVATE ${imgui_SOURCE_DIR} third_party/horizon)
target_compile_definitions(tmvs_moduletest PRIVATE ${TMVS_DEFINITIONS})
target_compile_options(tmvs_moduletest PRIVATE /EHsc /permissive- /utf-8)
target_link_libraries(tmvs_moduletest PRIVATE d3d9 shell32)
set_source_files_properties(tools/moduletest.cpp PROPERTIES COMPILE_OPTIONS /W4)
add_dependencies(tmvs_moduletest tmvs_modules tm_vibrant_shaders)

# Module logic test: the module states, the settings shared with the standalone, the checkpoint clips'
# sectors (development tool).
add_executable(tmvs_modulelogictest tools/modulelogictest.cpp)
target_link_libraries(tmvs_modulelogictest PRIVATE tmvs_clips tmvs_core)
target_compile_options(tmvs_modulelogictest PRIVATE ${TMVS_OPTIONS})

# The test tools write their log and data next to them (tools/testenv.cpp), never into the player's
# Documents\TrackMania\TMVS. Not the two that read the player's own files on purpose (packtest: the
# resource packs, replaytest: the replays).
set(TMVS_SANDBOXED_TESTS tmvs_aqtest tmvs_keystest tmvs_inlinehooktest tmvs_initest tmvs_sharetest tmvs_moodpicktest tmvs_intensitytest tmvs_clipstest tmvs_clipsbench
  tmvs_capwritertest tmvs_castertest tmvs_planereadtest tmvs_mp4test tmvs_gbuftest tmvs_loopbacktest tmvs_modulelogictest tmvs_msaatest
  tmvs_readbacktest tmvs_perfcputest tmvs_shaderpatchtest)
if(TMVS_MISC_TOOLS)
  list(APPEND TMVS_SANDBOXED_TESTS tmvs_topviewtest tmvs_splitstest)
endif()
foreach(t ${TMVS_SANDBOXED_TESTS})
  target_sources(${t} PRIVATE tools/testenv.cpp)
endforeach()

# --- CTest: ctest --test-dir build -C Release  (CI: -LE gpu) -----------------------------------------------
# Every test below runs from a clean checkout, without the game's files, and writes under its own folder.
# A test that cannot run here says "SKIP: ..." and returns 77, which CTest shows as skipped, not passed:
#   gbuftest   needs a folder with the game's shaders (tmvs_gbuftest <folder>)
#   label gpu  needs a graphics card with a Direct3D 9 device: no card, skipped; CI leaves them out (-LE gpu)
# Not registered: tools that need the player's own files (packtest: resource packs, replaytest: replays) and
# the development tools that take arguments or hardware encoders (mp4test, encbench, loopbacktest, clipsbench, ...).
enable_testing()
function(tmvs_add_test name)
  if(TARGET tmvs_${name})
    add_test(NAME ${name} COMMAND tmvs_${name} ${ARGN}
             WORKING_DIRECTORY "$<TARGET_FILE_DIR:tmvs_${name}>")
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
  endif()
endfunction()
foreach(t selflittest evenlighttest mirrormstest maincameratest legacymaterialstest intensitytest photoautotest blockdetailtest grassreachtest clipendtest minimaptest sharetest moodpicktest splitstest initest keystest
          inlinehooktest devicechaintest aqtest modulelogictest perfcputest capwritertest castertest horizontest clipstest gbuftest smoothtest)
  tmvs_add_test(${t})
endforeach()
if(Python3_FOUND)
  add_test(NAME scissororder COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_scissor_order.py"
           "${CMAKE_CURRENT_SOURCE_DIR}/src/pipeline.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin.cpp")
endif()
foreach(t msaatest planereadtest readbacktest topviewtest moduletest shaderpatchtest)
  tmvs_add_test(${t})
  if(TEST ${t})
    set_tests_properties(${t} PROPERTIES LABELS gpu)
  endif()
endforeach()

# Horizon menu preview: Horizon Host's own menu (its UI sources from a horizon-host checkout) with the four
# modules' pages, rendered into PNGs (tools/hzpreview.cpp; development tool). Only with a checkout:
# HORIZON_HOST_DIR, by default the tmvs-modules worktree (ABI 1.3: opens a page on a given tab) or horizon-host.
if(NOT DEFINED HORIZON_HOST_DIR)
  foreach(dir "${CMAKE_CURRENT_SOURCE_DIR}/../../horizon-host-wt-tmvs" "${CMAKE_CURRENT_SOURCE_DIR}/../../horizon-host")
    if(NOT HORIZON_HOST_DIR AND EXISTS "${dir}/src/host/ui/ui_menu.cpp")
      get_filename_component(HORIZON_HOST_DIR "${dir}" ABSOLUTE)
    endif()
  endforeach()
endif()
if(HORIZON_HOST_DIR AND EXISTS "${HORIZON_HOST_DIR}/src/host/ui/ui_menu.cpp")
  message(STATUS "Horizon menu preview: ${HORIZON_HOST_DIR}")
  add_executable(tmvs_hzpreview tools/hzpreview.cpp
    "${HORIZON_HOST_DIR}/src/host/ui/ui_style.cpp"
    "${HORIZON_HOST_DIR}/src/host/ui/ui_menu.cpp"
    "${HORIZON_HOST_DIR}/src/host/ui/ui_bar.cpp"
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx9.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp)
  # This repo's ABI header copy first (the fake host's table), Horizon's sources for its UI.
  target_include_directories(tmvs_hzpreview PRIVATE third_party/horizon ${imgui_SOURCE_DIR} "${HORIZON_HOST_DIR}/src")
  target_compile_definitions(tmvs_hzpreview PRIVATE ${TMVS_DEFINITIONS} UNICODE _UNICODE HZ_ASSETS="${HORIZON_HOST_DIR}/assets"
    TMVS_PACKAGING="${CMAKE_CURRENT_SOURCE_DIR}/packaging")
  file(STRINGS "${HORIZON_HOST_DIR}/src/host/ui/ui.h" TMVS_HZ_SELECT REGEX "selectPanelTab")
  if(TMVS_HZ_SELECT)
    target_compile_definitions(tmvs_hzpreview PRIVATE HZ_HAS_SELECT_TAB=1)
  endif()
  target_compile_options(tmvs_hzpreview PRIVATE /EHsc /permissive- /utf-8)
  target_link_libraries(tmvs_hzpreview PRIVATE d3d9 windowscodecs ole32)
  add_dependencies(tmvs_hzpreview tmvs_modules)
endif()

# Setup.exe: installs the files next to it (from the release zip) for the ModLoader or into
# the game folder as d3d9.dll. It deliberately carries no plugin inside itself: a setup with an
# embedded DLL looks like a dropper to virus scanners.
add_executable(tmvs_installer WIN32 tools/installer.cpp tools/installer.manifest)
target_include_directories(tmvs_installer PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(tmvs_installer PRIVATE ${TMVS_DEFINITIONS} UNICODE _UNICODE)
target_compile_options(tmvs_installer PRIVATE ${TMVS_OPTIONS})
target_link_libraries(tmvs_installer PRIVATE shell32 ole32 comctl32 version advapi32)
set_target_properties(tmvs_installer PROPERTIES OUTPUT_NAME "TM-Vibrant-Shaders-Setup")

# Release: cmake --build build --config Release --target release_zip (both products of this version)
#   dist/TMVS-<modules version>-horizon.zip  the four Horizon modules (horizon_zip above)
#   dist/TM-Vibrant-Shaders.zip
#     TM Vibrant Shaders/                 the ModLoader product folder (also the setup's source)
#       description.yaml
#       <version>/description.yaml, TMVibrantShaders.dll, soft_oal.dll, OpenAL-Soft-LICENSE.txt
#     TM-Vibrant-Shaders-Setup.exe        ModLoader or game-folder install, update, uninstall
#     README.txt, LICENSE.txt, THIRD_PARTY_NOTICES.txt
#   dist/TMVibrantShaders.dll, dist/openal-soft-<version>.tar.bz2 (OpenAL Soft's source), dist/SHA256SUMS.txt
set(TMVS_PACKAGING "${CMAKE_CURRENT_SOURCE_DIR}/packaging")
set(TMVS_DIST "${CMAKE_CURRENT_SOURCE_DIR}/dist")
set(TMVS_STAGE "${CMAKE_CURRENT_BINARY_DIR}/package")
set(TMVS_STAGE_PRODUCT "${TMVS_STAGE}/TM Vibrant Shaders")
add_custom_target(release_zip
  COMMAND ${CMAKE_COMMAND} -E rm -rf "${TMVS_STAGE}" "${TMVS_DIST}"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${TMVS_STAGE_PRODUCT}/${TM_SHADERS_VERSION}" "${TMVS_DIST}"
  COMMAND ${CMAKE_COMMAND} -E copy "${TMVS_PACKAGING}/description.yaml" "${TMVS_STAGE_PRODUCT}/description.yaml"
  COMMAND ${CMAKE_COMMAND} -E copy "${TMVS_PACKAGING}/version.yaml" "${TMVS_STAGE_PRODUCT}/${TM_SHADERS_VERSION}/description.yaml"
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:tm_vibrant_shaders> "${TMVS_STAGE_PRODUCT}/${TM_SHADERS_VERSION}/"
  COMMAND ${CMAKE_COMMAND} -E copy "${TMVS_OPENAL_SOFT_DLL}" "${TMVS_STAGE_PRODUCT}/${TM_SHADERS_VERSION}/"
  COMMAND ${CMAKE_COMMAND} -E copy "${TMVS_OPENAL_SOFT_LICENSE}" "${TMVS_STAGE_PRODUCT}/${TM_SHADERS_VERSION}/"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/build-mp/Release/d3d11.dll" "${TMVS_STAGE}/d3d11.dll"
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:tmvs_installer> "${TMVS_STAGE}/"
  COMMAND ${CMAKE_COMMAND} -E copy "${TMVS_PACKAGING}/README.txt" "${TMVS_STAGE}/README.txt"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" "${TMVS_STAGE}/LICENSE.txt"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" "${TMVS_STAGE}/THIRD_PARTY_NOTICES.txt"
  COMMAND ${CMAKE_COMMAND} -E chdir "${TMVS_STAGE}"
          ${CMAKE_COMMAND} -E tar cf "${TMVS_DIST}/TM-Vibrant-Shaders.zip" --format=zip
          "TM Vibrant Shaders" "TM-Vibrant-Shaders-Setup.exe" "d3d11.dll" "README.txt" "LICENSE.txt" "THIRD_PARTY_NOTICES.txt"
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:tm_vibrant_shaders> "${TMVS_DIST}/"
  # OpenAL Soft's source beside the binaries it ships (LGPL)
  COMMAND ${CMAKE_COMMAND} -E copy "${TMVS_OPENAL_SOFT_SOURCE}" "${TMVS_DIST}/"
  # The same core as Horizon modules: dist/TMVS-<modules version>-horizon.zip (horizon_zip's steps)
  ${TMVS_HORIZON_COMMANDS}
  COMMAND ${CMAKE_COMMAND} -DDIR=${TMVS_DIST} -P "${CMAKE_CURRENT_SOURCE_DIR}/packaging/sha256sums.cmake"
  DEPENDS tm_vibrant_shaders tmvs_installer tmvs_modules
  COMMENT "Packaging dist/TM-Vibrant-Shaders.zip"
  VERBATIM)
