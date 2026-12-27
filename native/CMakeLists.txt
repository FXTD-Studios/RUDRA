cmake_minimum_required(VERSION 3.24)

# RUDRA native: the layered C++ app described in docs/NATIVE_ARCHITECTURE.md.
# The dependency rule (a layer links only to layers below it) is enforced by
# PRIVATE linkage here and by tools/check_layers.py in CI.
project(RudraNative VERSION 1.5.2 LANGUAGES CXX)   # 1.2.0: the ACES 2 lock (package contract major 3); 1.2.1-1.2.3: first-run feedback; 1.2.4: security review; 1.2.5: 1.2.4 feedback, signed Windows builds; 1.2.6: 1.2.5 feedback, readiness report (QC JSON, ZIP EXR, offline AI fill, Linux package); 1.2.7: multi-role review fixes (clip fill hue and specks, v4.3 region view, QC speck rule, headless defaults); 1.2.8: AI fill in three places (the viewer's AI fill button, Reconstruct > AI generation, Deliver's one checkbox), the fill shown over the start-up wipe; 1.2.9: AI fill v4.3's last window whole (no lamp pumping or horizon step at the end of a shot), About's Licences line not cut off; 1.3.0: AI fill v5 with the thin hold, Output size in Deliver, the QC report's AI fill section, super-whites measured in the Source panel, the AI fill pre-flight; 1.3.1: analytic colour through the Source curve, Source sRGB and BT.1886 shoulder, flicker inside the AI fill in the QC report, the flicker fallback per fill region; 1.3.2: the OFX plug-in for Resolve and Nuke (Help > Install), AI fill in an installed app again (no tools/ import); 1.3.3: 1.3.2 feedback (AI fill manifest shipped, Nuke 13 and universal Mac OFX plug-in, Nuke-style sequences, EXR colourspace, DPX, EXR display window, Check compression measures every clip); 1.5.0: Auto, the Batch tab, Deliver presets and SDR as graded, clean skies, Keep super-whites finished, AI fill steadier and faster (v5 at 20 steps), the Log panel, the Media panel, the viewer timeline, the playback disk cache; 1.5.1: the plug-ins in Resolve and Nuke, After Effects and Premiere Pro on a Mac, ffmpeg in every package; 1.5.2: bright colours keep the SDR's hue; camera pixel profiles hidden
# The release label after the version: "beta.5" for the fifth public beta,
# empty for a final release. RUDRA_VERSION_LABEL is what the app shows.
set(RUDRA_RELEASE "" CACHE STRING "Pre-release tag appended to the version (empty for a release)")
if(RUDRA_RELEASE)
  set(RUDRA_VERSION_LABEL "${PROJECT_VERSION}-${RUDRA_RELEASE}")
else()
  set(RUDRA_VERSION_LABEL "${PROJECT_VERSION}")
endif()
# The Windows version resources' FILEFLAGS (app/windows, cli/windows): only a pre-release says so.
if(RUDRA_RELEASE)
  set(RUDRA_RC_FILEFLAGS "VS_FF_PRERELEASE")
else()
  set(RUDRA_RC_FILEFLAGS "0x0L")
endif()

# The commit the build was configured from, for master provenance (deliver/).
# Configure-time: rebuild after re-configuring to refresh it; "unknown" outside git.
set(RUDRA_BUILD_COMMIT "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
  execute_process(COMMAND "${GIT_EXECUTABLE}" --no-optional-locks rev-parse --short=12 HEAD
                  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" OUTPUT_VARIABLE _rudra_commit
                  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _rudra_git_rc)
  if(_rudra_git_rc EQUAL 0 AND _rudra_commit)
    set(RUDRA_BUILD_COMMIT "${_rudra_commit}")
  endif()
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RUDRA_BUILD_TESTS       "Build the GoogleTest suite"                        ON)
option(RUDRA_BUILD_CLI         "Build the headless rudra-native CLI"              ON)
option(RUDRA_BUILD_APP         "Build the Qt application (needs Qt 6)"            OFF)
option(RUDRA_STUDIO_PREVIEW    "Give the app its own preview name and settings"    OFF)
option(RUDRA_BUILD_HDR_PROBE   "Build rudra-hdr-probe and rudra-gpu-parity (Qt 6.6+)" OFF)
option(RUDRA_BUILD_RENDER      "Build the QRhi render library (Qt 6.6+)"          OFF)
if(RUDRA_BUILD_HDR_PROBE)
  set(RUDRA_BUILD_RENDER ON CACHE BOOL "" FORCE)
endif()
option(RUDRA_WITH_LIBTORCH     "Build the LibTorch inference backend"             OFF)
option(RUDRA_WITH_ONNXRUNTIME  "Build the ONNX Runtime inference backend"         OFF)
option(RUDRA_WITH_OCIO         "ACES v2 view through OpenColorIO 2.5.2 (infer/)"   OFF)
option(RUDRA_WITH_OPENCV       "Still decode in media/ (OpenCV core + imgcodecs)"  OFF)
option(RUDRA_BUILD_OFX         "Build the OFX plug-in (needs the OpenFX SDK)"       OFF)
option(RUDRA_BUILD_ADOBE       "Build RUDRA.aex for After Effects and Premiere Pro (needs Adobe's After Effects SDK)" OFF)
set(ONNXRUNTIME_ROOT "" CACHE PATH "ONNX Runtime package root (include/, lib/)")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
# 1.3.3 (30 Nov 2026, user report: Nuke 13 crashes with the OFX plug-in installed): since VS 2022 17.10, std::mutex's
# constructor is constexpr, and code built so crashes in mutex::lock when the process has an older msvcp140.dll loaded.
# A host loads its own runtime first (Nuke 13 ships one from before 17.10), and the plug-in runs inside the host, so
# the plug-in and every RUDRA library it links are built with the old constructor (Microsoft's documented switch).
# The app ships its own runtime and is not affected either way.
if(MSVC)
  add_compile_definitions(_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR)
endif()
include(RudraDeps)
include(RudraWarnings)
include(RudraTheme)

if(RUDRA_BUILD_TESTS)
  enable_testing()   # before app/, which adds its own Qt tests
endif()

add_subdirectory(platform)
add_subdirectory(core)
add_subdirectory(infer)
add_subdirectory(media)
# Qt collects the renderer's runtime dependencies when it finalizes the
# desktop executable. Both sibling directories need the imported targets.
if(RUDRA_BUILD_RENDER)
  find_package(Qt6 6.6 REQUIRED COMPONENTS Gui ShaderTools)
endif()
add_subdirectory(render)
add_subdirectory(deliver)
add_subdirectory(video)
add_subdirectory(engine)
add_subdirectory(ofx)   # roadmap 5.1: the picture always, the plug-in with RUDRA_BUILD_OFX
add_subdirectory(adobe)   # 1.5: the host layouts always, RUDRA.aex with RUDRA_BUILD_ADOBE

if(RUDRA_BUILD_CLI)
  add_subdirectory(cli)
endif()
if(RUDRA_BUILD_APP)
  add_subdirectory(app)
endif()
if(RUDRA_BUILD_TESTS)
  add_subdirectory(tests)
  # Shot keyframes, conform, correction logging, Dolby Vision RPU (20 Oct 2026):
  # their own test executable, rudra_conform_tests.
  add_subdirectory(tests/conform)
endif()

message(STATUS "RUDRA native: tests=${RUDRA_BUILD_TESTS} cli=${RUDRA_BUILD_CLI} app=${RUDRA_BUILD_APP} hdr_probe=${RUDRA_BUILD_HDR_PROBE} render=${RUDRA_BUILD_RENDER} "
               "libtorch=${RUDRA_WITH_LIBTORCH} onnxruntime=${RUDRA_WITH_ONNXRUNTIME} opencv=${RUDRA_WITH_OPENCV} ocio=${RUDRA_WITH_OCIO} ofx=${RUDRA_BUILD_OFX} adobe=${RUDRA_BUILD_ADOBE}")
