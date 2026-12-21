# core (librudra): types, colour, baseline, tiling, manifests. No Qt, no GPU
# API, no inference runtime: builds and tests headless (principle P6).
rudra_library(rudra_core SOURCES src/baseline.cpp src/fields.cpp src/source_curve.cpp src/auto_settings.cpp src/calibration.cpp src/reference_fit.cpp src/masks.cpp src/tiling.cpp src/model_manifest.cpp
              src/composite.cpp src/clip_fill.cpp src/gamut.cpp src/log_encode.cpp src/master.cpp src/measure.cpp src/compare.cpp
              src/grade.cpp src/hdr10.cpp src/metadata.cpp src/view.cpp src/view_ocio.cpp src/range.cpp src/aces_amf.cpp src/scopes.cpp src/viewport.cpp src/guides.cpp
              src/js_format.cpp src/scope_draw.cpp src/readouts.cpp src/hdr_card.cpp src/js_json.cpp src/copy_texts.cpp src/video_predict.cpp src/shadow_patch.cpp src/video_clock.cpp
              src/aces_v2.cpp src/aces_lock.cpp src/aces_v2_manifest.cpp src/timecode.cpp src/aces_v2_trims.cpp src/fill_region.cpp src/resample.cpp src/block_grid.cpp src/clean_skies.cpp src/dead_pixels.cpp src/motion_clean.cpp
              src/reflection.cpp src/curve_strip.cpp src/highlight_end.cpp src/corner_track.cpp src/reflection_track.cpp src/qa_metrics.cpp src/decimal.cpp)
target_link_libraries(rudra_core PUBLIC rudra::rudra_platform PRIVATE nlohmann_json::nlohmann_json)
# std::from_chars for double: Apple libc++ (Xcode 16, macOS 15) declares it deleted. Probed by compiling and linking
# with this toolchain, standard library and deployment target, not by compiler version or a feature macro;
# src/decimal.cpp falls back to a classic-locale stream where it is missing.
include(CheckCXXSourceCompiles)
check_cxx_source_compiles([=[
#include <charconv>
int main() { const char s[] = "1.5"; double v = 0; auto r = std::from_chars(s, s + 3, v); return r.ec == std::errc{} ? 0 : 1; }
]=] RUDRA_HAVE_FROM_CHARS_DOUBLE)
set_source_files_properties(src/decimal.cpp PROPERTIES COMPILE_DEFINITIONS "RUDRA_HAVE_FROM_CHARS_DOUBLE=$<BOOL:${RUDRA_HAVE_FROM_CHARS_DOUBLE}>")

set(QA_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/../../configs/qa_hdr_report.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${QA_CONFIG}")
file(READ "${QA_CONFIG}" QA_CONFIG_TEXT)
file(SHA256 "${QA_CONFIG}" QA_CONFIG_HASH)
configure_file(src/qa_config.hpp.in qa_config.hpp @ONLY)
target_sources(rudra_core PRIVATE src/qa_report.cpp)
set_source_files_properties(src/qa_report.cpp PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}")
# M2 (docs/roadmap/RUDRA_M2_QA_PORT_PLAN.md): the QA meter's arithmetic must equal NumPy's bit for bit, so no
# fused multiply-add in it (GCC and Clang contract by default on some targets; MSVC does not under /fp:precise).
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  set_source_files_properties(src/qa_metrics.cpp src/qa_report.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()
