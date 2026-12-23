# app: the Qt application. The shell needs Qt 6.4+ Widgets; the QRhi viewer in
# render/ (Phase 2) needs Qt 6.6+ with Qt Shader Tools (RUDRA_BUILD_RENDER), and
# the release builds use Qt 6.8 LTS (ADR-002). Without it the shell builds
# alone, as the CI Qt shell job checks.
# Network: the update check (updates.hpp) reads the releases feed.
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Network)
qt_standard_project_setup()

# The window and the look as a library: RUDRA and the app's Qt tests link it.
add_library(rudra_app_ui STATIC getting_started.cpp getting_started.hpp main_window.cpp main_window.hpp layout.cpp title_bar.cpp viewer_toolbar.cpp flow_layout.cpp flow_layout.hpp widgets.cpp widgets.hpp source_panel.cpp source_panel.hpp scope_widgets.cpp scope_widgets.hpp region_editor.cpp region_editor.hpp model_dialogs.cpp model_dialogs.hpp export_sheet.cpp export_sheet.hpp video_queues.cpp video_queues.hpp queue_window.cpp queue_window.hpp workflow_check.cpp workflow_check.hpp headroom_check.cpp headroom_check.hpp preset_check.cpp preset_check.hpp theme.cpp theme.hpp startup.cpp startup.hpp updates.cpp updates.hpp playback.cpp playback.hpp aces_master.cpp aces_master.hpp aces_engine.cpp aces_engine.hpp deliver_choice.cpp deliver_choice.hpp deliver_tab.cpp genfill_job.cpp genfill_swap.cpp genfill_job.hpp genfill_review.cpp genfill_review.hpp genfill_preview.cpp genfill_preview.hpp ai_prompt_bar.cpp batch_queue.cpp batch_queue.hpp batch_preflight.cpp batch_preflight.hpp batch_page.cpp batch_page.hpp batch_tab.cpp clean_compression.cpp clean_compression.hpp colorist_tab.cpp export_tab.cpp project_tab.cpp headroom_tab.cpp edl.cpp edl.hpp json_lines.hpp paths.hpp splash.cpp splash.hpp simple_ui.cpp coach_marks.cpp coach_marks.hpp model_downloads.cpp model_downloads.hpp about_models.cpp system_check.cpp system_check.hpp colour_view.cpp media_library.cpp media_library.hpp media_scan.cpp media_scan.hpp log_panel.cpp log_panel.hpp disk_cache.cpp disk_cache.hpp pixel_scan.cpp pixel_scan.hpp live_scan.cpp live_scan.hpp dead_pixels_view.cpp dead_pixels_view.hpp pixel_profile.cpp pixel_profile.hpp timeline.cpp timeline_ctl.cpp qc_report.cpp qc_report.hpp ofx_install.cpp ofx_install.hpp ofx_install_ui.cpp reflection_panel.cpp)
target_include_directories(rudra_app_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(rudra_app_ui PUBLIC Qt6::Widgets Qt6::Network rudra::rudra_engine rudra::rudra_infer rudra::rudra_video
                      PRIVATE nlohmann_json::nlohmann_json rudra_ofx_process)   # ofx: engine_config_path (Help > Install the OFX plug-in)
if(RUDRA_STUDIO_PREVIEW)
  target_compile_definitions(rudra_app_ui PUBLIC RUDRA_STUDIO_PREVIEW)
endif()
if(TARGET rudra_render_gpu)
  target_link_libraries(rudra_app_ui PUBLIC rudra::rudra_render_gpu)
  target_compile_definitions(rudra_app_ui PUBLIC RUDRA_APP_VIEWER)
endif()
if(WIN32)
  target_compile_definitions(rudra_app_ui PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(rudra_app_ui PUBLIC dwmapi)   # title_bar.cpp: the dark window frame
endif()
rudra_warnings(rudra_app_ui)
if(MSVC)   # 1.2.6: main_window.cpp is near MSVC's default section limit too (C1128)
  target_compile_options(rudra_app_ui PRIVATE /bigobj)
endif()

# The look (Phase 3 step 1): Plex (OFL) and the sheet generated from
# ui/theme.css by the rudra_theme target (cmake/RudraTheme.cmake).
add_dependencies(rudra_app_ui rudra_theme)
set_source_files_properties("${RUDRA_THEME_DIR}/studio.qss" "${RUDRA_THEME_DIR}/tokens.txt"
                            PROPERTIES GENERATED TRUE)
set_source_files_properties("${RUDRA_THEME_DIR}/studio.qss" PROPERTIES QT_RESOURCE_ALIAS studio.qss)
set_source_files_properties("${RUDRA_THEME_DIR}/tokens.txt" PROPERTIES QT_RESOURCE_ALIAS tokens.txt)
qt_add_resources(rudra_app_ui theme PREFIX /theme FILES "${RUDRA_THEME_DIR}/studio.qss" "${RUDRA_THEME_DIR}/tokens.txt")
# 18 Nov 2026 (1.2.6): the drop-down arrow the sheet draws on every QComboBox (studio.qss.in).
qt_add_resources(rudra_app_ui chrome PREFIX /chrome BASE "${CMAKE_CURRENT_SOURCE_DIR}/theme"
                 FILES "${CMAKE_CURRENT_SOURCE_DIR}/theme/combo-arrow.png" "${CMAKE_CURRENT_SOURCE_DIR}/theme/combo-arrow@2x.png"
                       "${CMAKE_CURRENT_SOURCE_DIR}/theme/spin-up.png" "${CMAKE_CURRENT_SOURCE_DIR}/theme/spin-up@2x.png"
                       "${CMAKE_CURRENT_SOURCE_DIR}/theme/qc_report.css")
file(GLOB rudra_fonts CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/fonts/*.ttf")
qt_add_resources(rudra_app_ui fonts PREFIX / FILES ${rudra_fonts} BASE "${CMAKE_CURRENT_SOURCE_DIR}")
# The mark: the app icon of the 13 Nov 2026 brand (ui/assets/brand/png), the same as the exe and the Dock.
# It was the earlier half-moon mark on the start screen and in About while the icon had changed.
set_source_files_properties("${PROJECT_SOURCE_DIR}/../ui/assets/brand/png/rudra-icon-256.png" PROPERTIES QT_RESOURCE_ALIAS rudra-mark.png)
# The full-size mark for the start screen (splash.cpp), sharp on HiDPI.
set_source_files_properties("${PROJECT_SOURCE_DIR}/../ui/assets/brand/png/rudra-icon-1024.png" PROPERTIES QT_RESOURCE_ALIAS rudra-mark-large.png)
qt_add_resources(rudra_app_ui assets PREFIX /assets FILES "${PROJECT_SOURCE_DIR}/../ui/assets/brand/png/rudra-icon-256.png"
                 "${PROJECT_SOURCE_DIR}/../ui/assets/brand/png/rudra-icon-1024.png")

# The executable and its identity: the icon, the version, and on macOS the
# bundle's Info.plist (HiDPI, the EDR display, the minimum system).
set(_rudra_icon_sources "")
if(APPLE)
  set(_rudra_icon_sources "${CMAKE_CURRENT_SOURCE_DIR}/icons/rudra.icns")
  set_source_files_properties(${_rudra_icon_sources} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
elseif(WIN32)
  enable_language(RC)   # the project is CXX only; Ninja builds need RC for the .rc
  configure_file(windows/rudra.rc.in "${CMAKE_CURRENT_BINARY_DIR}/rudra.rc" @ONLY)
  set(_rudra_icon_sources "${CMAKE_CURRENT_BINARY_DIR}/rudra.rc")
endif()
qt_add_executable(RUDRA main.cpp ${_rudra_icon_sources})
target_link_libraries(RUDRA PRIVATE rudra_app_ui)
target_compile_definitions(RUDRA PRIVATE RUDRA_VERSION_LABEL="${RUDRA_VERSION_LABEL}")
rudra_warnings(RUDRA)
rudra_stage_onnxruntime(RUDRA)
set_target_properties(RUDRA PROPERTIES
  WIN32_EXECUTABLE ON
  MACOSX_BUNDLE ON
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/macos/Info.plist.in"
  MACOSX_BUNDLE_GUI_IDENTIFIER "com.fxtdstudios.rudra"
  MACOSX_BUNDLE_BUNDLE_NAME "RUDRA"
  MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${RUDRA_VERSION_LABEL}"
  MACOSX_BUNDLE_ICON_FILE "rudra.icns"
  MACOSX_BUNDLE_COPYRIGHT "Copyright 2026 FXTD Studios. GNU AGPL-3.0.")

# The window against the Studio page, offscreen (Phase 3): its menubar, keys
# and actions (tests/golden/actions), and the look as it resolves.
if(RUDRA_BUILD_TESTS)
  find_package(Qt6 6.4 REQUIRED COMPONENTS Test)
  add_executable(rudra_app_tests tests/test_app.cpp)
  target_link_libraries(rudra_app_tests PRIVATE rudra_app_ui Qt6::Test nlohmann_json::nlohmann_json GTest::gtest)
  # Prefer the headers of the linked GTest over unrelated dependency prefixes
  # (e.g. a Conda JSON package that also exposes another GTest version).
  target_include_directories(rudra_app_tests BEFORE PRIVATE
                             $<TARGET_PROPERTY:GTest::gtest,INTERFACE_INCLUDE_DIRECTORIES>)
  target_compile_definitions(rudra_app_tests PRIVATE RUDRA_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/tests/golden")
  rudra_warnings(rudra_app_tests)
  # 1.2.6: test_app.cpp has grown past MSVC's default section limit (C1128); /bigobj lifts it.
  if(MSVC)
    target_compile_options(rudra_app_tests PRIVATE /bigobj)
    # 6 Dec 2026: symbols in Release too, so a crash in the tests prints its function, file and line (test_app.cpp's
    # main installs the handler).
    target_compile_options(rudra_app_ui PRIVATE /Zi /FS)
    target_compile_options(rudra_app_tests PRIVATE /Zi /FS)
    target_link_options(rudra_app_tests PRIVATE /DEBUG)
    target_link_libraries(rudra_app_tests PRIVATE dbghelp)
  endif()
  rudra_stage_onnxruntime(rudra_app_tests)
  include(GoogleTest)
  # RC1 (19 Dec 2026): each test gets 300 s (the longest takes about 20 s), so a hang fails one test, not the job.
gtest_discover_tests(rudra_app_tests TEST_PREFIX "app." PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300
                       DISCOVERY_MODE PRE_TEST)
endif()
