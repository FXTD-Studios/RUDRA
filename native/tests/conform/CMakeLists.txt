# Roadmap 4.3, 5.2, 5.4 and 5.5 (20 Oct 2026): shot keyframes, the correction
# log, conform by shot and the Dolby Vision RPU, in an executable of their own.
add_executable(rudra_conform_tests test_shot_grades.cpp test_conform.cpp test_correction_log.cpp test_dolby_vision.cpp)
target_link_libraries(rudra_conform_tests PRIVATE rudra::rudra_core rudra::rudra_deliver rudra::rudra_video
                      nlohmann_json::nlohmann_json GTest::gtest_main)
target_include_directories(rudra_conform_tests BEFORE PRIVATE
                           $<TARGET_PROPERTY:GTest::gtest,INTERFACE_INCLUDE_DIRECTORIES>)
target_compile_definitions(rudra_conform_tests PRIVATE RUDRA_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/tests/golden")
if(RUDRA_BUILD_CLI)
  add_dependencies(rudra_conform_tests rudra-native)
  target_compile_definitions(rudra_conform_tests PRIVATE RUDRA_CLI_PATH="$<TARGET_FILE:rudra-native>")
endif()
if(RUDRA_WITH_OPENCV)   # the movie export
  target_sources(rudra_conform_tests PRIVATE test_shot_export.cpp test_conform_movie.cpp)
endif()
rudra_warnings(rudra_conform_tests)
include(GoogleTest)
gtest_discover_tests(rudra_conform_tests DISCOVERY_MODE PRE_TEST)

# The OFX plug-in's picture (roadmap 5.1), and, with the plug-in built and the
# SDK's HostSupport available, the plug-in in a test host.
target_sources(rudra_conform_tests PRIVATE test_ofx_process.cpp test_ofx_engine.cpp test_ofx_fill.cpp)   # test_ofx_fill: AI fill (26 Nov 2026)
target_link_libraries(rudra_conform_tests PRIVATE rudra_ofx_process)
# RUDRA.aex's host layouts and parameters (1.5, 20 Dec 2026): no Adobe SDK needed.
target_sources(rudra_conform_tests PRIVATE test_adobe_pixels.cpp test_adobe_fill.cpp)   # test_adobe_fill: AI fill (23 Dec 2026)
target_link_libraries(rudra_conform_tests PRIVATE rudra_adobe_pixels)
# AI fill's windows in the Adobe hosts on a Mac (25 Dec 2026): no SDK needed.
if(APPLE)
  add_executable(rudra_adobe_ui_tests test_adobe_ui_mac.cpp adobe_host_window_mac.mm)
  set_target_properties(rudra_adobe_ui_tests PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
  set_source_files_properties(adobe_host_window_mac.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  target_link_libraries(rudra_adobe_ui_tests PRIVATE rudra_adobe_ui_mac GTest::gtest_main)
  target_include_directories(rudra_adobe_ui_tests BEFORE PRIVATE $<TARGET_PROPERTY:GTest::gtest,INTERFACE_INCLUDE_DIRECTORIES>)
  gtest_discover_tests(rudra_adobe_ui_tests DISCOVERY_MODE PRE_TEST PROPERTIES RUN_SERIAL ON)
endif()
# The learned route's tests talk to a stand-in for `rudra-native aces-v2-serve` (25 Nov 2026).
add_executable(rudra_ofx_fake_engine ofx_fake_engine.cpp)
target_link_libraries(rudra_ofx_fake_engine PRIVATE nlohmann_json::nlohmann_json)
add_dependencies(rudra_conform_tests rudra_ofx_fake_engine)
target_compile_definitions(rudra_conform_tests PRIVATE RUDRA_OFX_FAKE_ENGINE="$<TARGET_FILE:rudra_ofx_fake_engine>")
if(RUDRA_OFX_HOST_TEST)
  add_executable(rudra_ofx_host_tests test_ofx_host.cpp)
  set_target_properties(rudra_ofx_host_tests PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)   # gnu++17, as the 1.5 SDK: it tests the `linux` macro
  target_link_libraries(rudra_ofx_host_tests PRIVATE rudra_ofx_hostsupport $<LINK_ONLY:rudra_ofx_process> GTest::gtest_main)
  target_include_directories(rudra_ofx_host_tests PRIVATE ${PROJECT_SOURCE_DIR}/ofx)
  target_include_directories(rudra_ofx_host_tests BEFORE PRIVATE $<TARGET_PROPERTY:GTest::gtest,INTERFACE_INCLUDE_DIRECTORIES>)
  target_compile_definitions(rudra_ofx_host_tests PRIVATE RUDRA_OFX_BUNDLE_DIR="${CMAKE_BINARY_DIR}"
                             RUDRA_OFX_FAKE_ENGINE="$<TARGET_FILE:rudra_ofx_fake_engine>")   # 1.3.2: Suggest prompt's stand-in
  add_dependencies(rudra_ofx_host_tests rudra_ofx_plugin rudra_ofx_fake_engine)
  gtest_discover_tests(rudra_ofx_host_tests DISCOVERY_MODE PRE_TEST)
  # 25 Dec 2026: the same pictures in a host that takes no message on the node.
  add_test(NAME rudra_ofx_host_without_messages COMMAND rudra_ofx_host_tests "--gtest_filter=OfxHost.ARenderIsTheMasterChainsPicture:OfxHost.The*Picture*")
  set_tests_properties(rudra_ofx_host_without_messages PROPERTIES ENVIRONMENT "RUDRA_OFX_TEST_NO_MESSAGES=1")
  # And in a host of Resolve's name, which divides the colour by the alpha.
  add_test(NAME rudra_ofx_host_as_resolve COMMAND rudra_ofx_host_tests "--gtest_filter=OfxHost.AMatte*:OfxHost.ARenderIs*:OfxHost.TheParameters*")
  set_tests_properties(rudra_ofx_host_as_resolve PROPERTIES ENVIRONMENT "RUDRA_OFX_TEST_AS_RESOLVE=1")
  # And in a host of Nuke's name, which stops at a node that carries an error.
  add_test(NAME rudra_ofx_host_as_nuke COMMAND rudra_ofx_host_tests)
  set_tests_properties(rudra_ofx_host_as_nuke PROPERTIES ENVIRONMENT "RUDRA_OFX_TEST_AS_NUKE=1")
endif()
