# cli: rudra-native. Core, infer, media and deliver; must link without Qt.
add_executable(rudra-native main.cpp deliver.cpp ffmpeg_check.cpp qa.cpp)
target_link_libraries(rudra-native PRIVATE rudra::rudra_infer rudra::rudra_deliver rudra::rudra_video nlohmann_json::nlohmann_json)
if(RUDRA_WITH_OPENCV)
  # `master`, `master-check` and `video` need still decode (the spool is PNG).
  target_sources(rudra-native PRIVATE master.cpp video.cpp batch.cpp bench_clip_fill.cpp)
  target_link_libraries(rudra-native PRIVATE rudra::rudra_media)
endif()
# ACES v2 staged master (core/aces_v2.hpp): needs still decode, LibTorch and OCIO 2.5.2.
# G1 runs through LibTorch (bit parity with Python) or ONNX Runtime (DirectML; tolerance).
if(RUDRA_WITH_OPENCV AND RUDRA_WITH_OCIO AND (RUDRA_WITH_LIBTORCH OR RUDRA_WITH_ONNXRUNTIME))
  target_sources(rudra-native PRIVATE aces_v2_cmd.cpp aces_v2_serve.cpp aces_v2_inputs.cpp aces_v2_log.cpp aces_v2_deliver.cpp aces_v2_monitor.cpp)
  target_compile_definitions(rudra-native PRIVATE RUDRA_HAVE_ACES_V2
    $<$<BOOL:${RUDRA_WITH_LIBTORCH}>:RUDRA_HAVE_LIBTORCH_ACES> $<$<BOOL:${RUDRA_WITH_ONNXRUNTIME}>:RUDRA_HAVE_ORT_ACES>)
endif()
if(WIN32)
  # 16 Nov 2026 (1.2.5): a version resource, as RUDRA.exe has. SignPath signs a file only when its
  # product name and version are the release's (docs/CODE_SIGNING_POLICY.md).
  enable_language(RC)
  configure_file(windows/rudra-native.rc.in "${CMAKE_CURRENT_BINARY_DIR}/rudra-native.rc" @ONLY)
  target_sources(rudra-native PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/rudra-native.rc")
endif()
target_compile_definitions(rudra-native PRIVATE RUDRA_VERSION_LABEL="${RUDRA_VERSION_LABEL}")
rudra_warnings(rudra-native)
rudra_stage_onnxruntime(rudra-native)
if(RUDRA_BUILD_TESTS)
  # RC1: `rudra-native version` names the release, not 0.1.0.
  add_test(NAME cli.VersionIsTheRelease COMMAND rudra-native version)
  set_tests_properties(cli.VersionIsTheRelease PROPERTIES PASS_REGULAR_EXPRESSION "^rudra-native ${RUDRA_VERSION_LABEL} \\(model contract")
endif()

# clip_fill_probe (17 Oct 2026): the shipped clip fill as a file-in/file-out tool, for
# PeakNet's data and native scoring (training/peaknet/). Core only, no Qt, no OpenCV.
add_executable(clip_fill_probe ../tools/clip_fill_probe.cpp)
target_link_libraries(clip_fill_probe PRIVATE rudra::rudra_core)
rudra_warnings(clip_fill_probe)

# Explicit development target only. No change to installed binaries.
add_executable(sequence_probe EXCLUDE_FROM_ALL ../tools/sequence_probe.cpp)
target_link_libraries(sequence_probe PRIVATE rudra::rudra_deliver)
rudra_warnings(sequence_probe)
