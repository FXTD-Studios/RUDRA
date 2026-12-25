# adobe: RUDRA as an After Effects API effect, for After Effects and Premiere Pro (1.5, 20 Dec 2026).
#
# rudra_adobe_pixels (host layouts, the parameters, the render call, AI fill's buttons; no Adobe SDK) is always built and tested. The
# plug-in itself, RUDRA.aex or RUDRA.plugin, needs Adobe's After Effects SDK, which Adobe gives to a signed-in Adobe ID under its own
# licence and which is not redistributed here: set RUDRA_AE_SDK_DIR to the unpacked SDK (Examples/Headers,
# Examples/Util, Examples/Resources) and build with -DRUDRA_BUILD_ADOBE=ON. On a Mac (25 Dec 2026) it is RUDRA.plugin, made
# with the SDK's Mac download and Xcode's Rez: scripts/build_adobe_mac.sh.
rudra_library(rudra_adobe_pixels SOURCES adobe_pixels.cpp adobe_fill.cpp)   # adobe_fill: AI fill (23 Dec 2026)
target_include_directories(rudra_adobe_pixels PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(rudra_adobe_pixels PUBLIC rudra_ofx_process)

# AI fill's windows on a Mac need no SDK either: built and tested on every Mac (tests/conform/test_adobe_ui_mac.cpp).
if(APPLE)
  add_library(rudra_adobe_ui_mac STATIC adobe_ui_mac.mm)
  set_target_properties(rudra_adobe_ui_mac PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON
                        CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
  target_compile_options(rudra_adobe_ui_mac PRIVATE -fobjc-arc)
  target_include_directories(rudra_adobe_ui_mac PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../ofx)
  target_link_libraries(rudra_adobe_ui_mac PUBLIC "-framework AppKit" "-framework Foundation")
endif()

if(NOT RUDRA_BUILD_ADOBE)
  return()
endif()
if(NOT WIN32 AND NOT APPLE)
  message(FATAL_ERROR "RUDRA_BUILD_ADOBE: After Effects and Premiere Pro run on Windows and macOS")
endif()
set(RUDRA_AE_SDK_DIR "" CACHE PATH "Adobe After Effects SDK, unpacked (the folder holding Examples/)")
set(_ae ${RUDRA_AE_SDK_DIR}/Examples)
if(WIN32)
  set(_ae_resource PiPLtool.exe)
else()
  set(_ae_resource AE_General.r)
endif()
if(NOT EXISTS ${_ae}/Headers/AE_Effect.h OR NOT EXISTS ${_ae}/Resources/${_ae_resource})
  message(FATAL_ERROR "RUDRA_AE_SDK_DIR (${RUDRA_AE_SDK_DIR}) is not this system's After Effects SDK, unpacked "
                      "(no Examples/Headers/AE_Effect.h or Examples/Resources/${_ae_resource})")
endif()

foreach(t rudra_platform rudra_core rudra_deliver rudra_ofx_process rudra_adobe_pixels)
  set_property(TARGET ${t} PROPERTY POSITION_INDEPENDENT_CODE ON)
endforeach()

if(WIN32)
  # The PiPL, as the SDK's own Windows projects make it: preprocess the .r, PiPLtool, preprocess again, then rc.
  set(_pipl_r ${CMAKE_CURRENT_SOURCE_DIR}/RUDRA_PiPL.r)
  set(_rr ${CMAKE_CURRENT_BINARY_DIR}/RUDRA_PiPL.rr)
  set(_rrc ${CMAKE_CURRENT_BINARY_DIR}/RUDRA_PiPL.rrc)
  set(_rc ${CMAKE_CURRENT_BINARY_DIR}/RUDRA_PiPL.rc)
  set(_inc /I "${_ae}/Headers" /I "${_ae}/Headers/SP" /I "${_ae}/Headers/Win" /I "${_ae}/Resources" /I "${_ae}/Util")
  add_custom_command(OUTPUT ${_rc}
    COMMAND ${CMAKE_CXX_COMPILER} ${_inc} /EP /D MSWindows "${_pipl_r}" > "${_rr}"
    COMMAND "${_ae}/Resources/PiPLtool.exe" "${_rr}" "${_rrc}"
    COMMAND ${CMAKE_CXX_COMPILER} /D MSWindows /EP "${_rrc}" > "${_rc}"
    DEPENDS ${_pipl_r} ${CMAKE_CURRENT_SOURCE_DIR}/rudra_version.h
    COMMENT "RUDRA.aex: the PiPL resource"
    VERBATIM)

  add_library(rudra_adobe_plugin MODULE plugin.cpp adobe_ui_win.cpp ${_rc})   # adobe_ui_win: AI fill's windows
  target_include_directories(rudra_adobe_plugin PRIVATE ${_ae}/Headers ${_ae}/Headers/SP ${_ae}/Headers/Win ${_ae}/Util
                             ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(rudra_adobe_plugin PRIVATE MSWindows WIN32 _WINDOWS RUDRA_VERSION_LABEL="${RUDRA_VERSION_LABEL}")
  target_link_libraries(rudra_adobe_plugin PRIVATE $<LINK_ONLY:rudra_adobe_pixels> $<LINK_ONLY:rudra_ofx_process> user32 gdi32 comctl32)
  target_include_directories(rudra_adobe_plugin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../ofx)
  set_target_properties(rudra_adobe_plugin PROPERTIES OUTPUT_NAME RUDRA SUFFIX ".aex" CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
else()
  # RUDRA.plugin: Contents/MacOS/RUDRA, and the PiPL as Contents/Resources/RUDRA.rsrc, as the SDK's Xcode projects make it.
  # Rez gets one file that the compiler has read the headers into: Rez's own search for headers has changed over the years.
  find_program(RUDRA_XCRUN xcrun REQUIRED)
  execute_process(COMMAND ${RUDRA_XCRUN} --find Rez OUTPUT_VARIABLE _rez OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _no_rez ERROR_QUIET)
  if(_no_rez OR NOT EXISTS "${_rez}")
    message(FATAL_ERROR "RUDRA_BUILD_ADOBE: no Rez (xcrun --find Rez). Install Xcode, or its command line tools: xcode-select --install")
  endif()
  set(_pipl_r ${CMAKE_CURRENT_SOURCE_DIR}/RUDRA_PiPL.r)
  set(_rsrc ${CMAKE_CURRENT_BINARY_DIR}/RUDRA.rsrc)
  set(_rez_in ${CMAKE_CURRENT_BINARY_DIR}/RUDRA_PiPL.rez.r)
  add_custom_command(OUTPUT ${_rsrc}
    COMMAND ${RUDRA_XCRUN} --sdk macosx clang -E -P -x c -arch arm64 "-I${_ae}/Headers" "-I${_ae}/Headers/SP" "-I${_ae}/Resources"
            "-I${_ae}/Util" "${_pipl_r}" -o "${_rez_in}"
    COMMAND "${_rez}" -o "${_rsrc}" -d SystemSevenOrLater=1 -useDF "${_rez_in}"
    DEPENDS ${_pipl_r} ${CMAKE_CURRENT_SOURCE_DIR}/rudra_version.h
    COMMENT "RUDRA.plugin: the PiPL resource"
    VERBATIM)
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/version.txt "${PROJECT_VERSION}\n")
  add_library(rudra_adobe_plugin MODULE plugin.cpp ${_rsrc} ${CMAKE_CURRENT_BINARY_DIR}/version.txt)
  set_source_files_properties(${_rsrc} ${CMAKE_CURRENT_BINARY_DIR}/version.txt PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_include_directories(rudra_adobe_plugin PRIVATE ${_ae}/Headers ${_ae}/Headers/SP ${_ae}/Util ${CMAKE_CURRENT_SOURCE_DIR}
                             ${CMAKE_CURRENT_SOURCE_DIR}/../ofx)
  target_compile_definitions(rudra_adobe_plugin PRIVATE RUDRA_VERSION_LABEL="${RUDRA_VERSION_LABEL}")
  target_link_libraries(rudra_adobe_plugin PRIVATE rudra_adobe_ui_mac $<LINK_ONLY:rudra_adobe_pixels> $<LINK_ONLY:rudra_ofx_process>)
  set_target_properties(rudra_adobe_plugin PROPERTIES OUTPUT_NAME RUDRA CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON
                        CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
                        BUNDLE ON BUNDLE_EXTENSION plugin MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in)
  # Only the hosts' two entry points leave the plug-in, as for the OFX one.
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/exports.txt "_EffectMain\n_PluginDataEntryFunction2\n")
  target_link_options(rudra_adobe_plugin PRIVATE "LINKER:-exported_symbols_list,${CMAKE_CURRENT_BINARY_DIR}/exports.txt")
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/PkgInfo "eFKTFXTC")
  add_custom_command(TARGET rudra_adobe_plugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_BINARY_DIR}/PkgInfo $<TARGET_BUNDLE_CONTENT_DIR:rudra_adobe_plugin>/PkgInfo
    VERBATIM)
endif()

# The built plug-in in a stand-in for both hosts (23 Dec 2026): tests/conform/test_adobe_host.cpp. adobe_fill.cpp again, for
# reading the hidden parameter. The stand-in fill job is the OFX tests' (tests/conform, added after this folder).
if(RUDRA_BUILD_TESTS)
  add_executable(rudra_adobe_host_tests ${PROJECT_SOURCE_DIR}/tests/conform/test_adobe_host.cpp)
  set_target_properties(rudra_adobe_host_tests PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
  target_include_directories(rudra_adobe_host_tests BEFORE PRIVATE $<TARGET_PROPERTY:GTest::gtest,INTERFACE_INCLUDE_DIRECTORIES>)
  target_include_directories(rudra_adobe_host_tests PRIVATE ${_ae}/Headers ${_ae}/Headers/SP ${_ae}/Util
                             ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../ofx)
  target_compile_definitions(rudra_adobe_host_tests PRIVATE RUDRA_AEX="$<TARGET_FILE:rudra_adobe_plugin>"
                             RUDRA_OFX_FAKE_ENGINE="$<TARGET_FILE:rudra_ofx_fake_engine>")
  target_link_libraries(rudra_adobe_host_tests PRIVATE $<LINK_ONLY:rudra_adobe_pixels> GTest::gtest_main)
  if(WIN32)
    target_sources(rudra_adobe_host_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests/conform/adobe_host_window_win.cpp)
    target_include_directories(rudra_adobe_host_tests PRIVATE ${_ae}/Headers/Win)
    target_compile_definitions(rudra_adobe_host_tests PRIVATE MSWindows WIN32 _WINDOWS)
    target_link_libraries(rudra_adobe_host_tests PRIVATE user32)
  else()
    target_sources(rudra_adobe_host_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests/conform/adobe_host_window_mac.mm)
    set_source_files_properties(${PROJECT_SOURCE_DIR}/tests/conform/adobe_host_window_mac.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    target_link_libraries(rudra_adobe_host_tests PRIVATE "-framework AppKit" "-framework Foundation")
  endif()
  if(MSVC)
    target_compile_options(rudra_adobe_host_tests PRIVATE /utf-8)
  endif()
  add_dependencies(rudra_adobe_host_tests rudra_adobe_plugin rudra_ofx_fake_engine)
  include(GoogleTest)
  gtest_discover_tests(rudra_adobe_host_tests DISCOVERY_MODE PRE_TEST PROPERTIES RUN_SERIAL ON)   # one window at a time
endif()
