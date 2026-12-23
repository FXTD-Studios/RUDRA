# adobe: RUDRA as an After Effects API effect, for After Effects and Premiere Pro (1.5, 20 Dec 2026).
#
# rudra_adobe_pixels (host layouts, the parameters, the render call, AI fill's buttons; no Adobe SDK) is always built and tested. The
# plug-in itself, RUDRA.aex, needs Adobe's After Effects SDK, which Adobe gives to a signed-in Adobe ID under its own
# licence and which is not redistributed here: set RUDRA_AE_SDK_DIR to the unpacked SDK (Examples/Headers,
# Examples/Util, Examples/Resources/PiPLtool.exe) and build with -DRUDRA_BUILD_ADOBE=ON (Windows).
rudra_library(rudra_adobe_pixels SOURCES adobe_pixels.cpp adobe_fill.cpp)   # adobe_fill: AI fill (23 Dec 2026)
target_include_directories(rudra_adobe_pixels PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(rudra_adobe_pixels PUBLIC rudra_ofx_process)

if(NOT RUDRA_BUILD_ADOBE)
  return()
endif()
if(NOT WIN32)
  message(FATAL_ERROR "RUDRA_BUILD_ADOBE: the .aex is built on Windows (a macOS .plugin bundle is not set up yet)")
endif()
set(RUDRA_AE_SDK_DIR "" CACHE PATH "Adobe After Effects SDK, unpacked (the folder holding Examples/)")
set(_ae ${RUDRA_AE_SDK_DIR}/Examples)
if(NOT EXISTS ${_ae}/Headers/AE_Effect.h OR NOT EXISTS ${_ae}/Resources/PiPLtool.exe)
  message(FATAL_ERROR "RUDRA_AE_SDK_DIR (${RUDRA_AE_SDK_DIR}) is not an unpacked After Effects SDK "
                      "(no Examples/Headers/AE_Effect.h or Examples/Resources/PiPLtool.exe)")
endif()

foreach(t rudra_platform rudra_core rudra_deliver rudra_ofx_process rudra_adobe_pixels)
  set_property(TARGET ${t} PROPERTY POSITION_INDEPENDENT_CODE ON)
endforeach()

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

# The built plug-in in a stand-in for both hosts (23 Dec 2026): tests/conform/test_adobe_host.cpp. adobe_fill.cpp again, for
# reading the hidden parameter. The stand-in fill job is the OFX tests' (tests/conform, added after this folder).
if(RUDRA_BUILD_TESTS)
  add_executable(rudra_adobe_host_tests ${PROJECT_SOURCE_DIR}/tests/conform/test_adobe_host.cpp)
  set_target_properties(rudra_adobe_host_tests PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
  target_include_directories(rudra_adobe_host_tests BEFORE PRIVATE $<TARGET_PROPERTY:GTest::gtest,INTERFACE_INCLUDE_DIRECTORIES>)
  target_include_directories(rudra_adobe_host_tests PRIVATE ${_ae}/Headers ${_ae}/Headers/SP ${_ae}/Headers/Win ${_ae}/Util
                             ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../ofx)
  target_compile_definitions(rudra_adobe_host_tests PRIVATE MSWindows WIN32 _WINDOWS RUDRA_AEX="$<TARGET_FILE:rudra_adobe_plugin>"
                             RUDRA_OFX_FAKE_ENGINE="$<TARGET_FILE:rudra_ofx_fake_engine>")
  target_link_libraries(rudra_adobe_host_tests PRIVATE $<LINK_ONLY:rudra_adobe_pixels> GTest::gtest_main user32)
  if(MSVC)
    target_compile_options(rudra_adobe_host_tests PRIVATE /utf-8)
  endif()
  add_dependencies(rudra_adobe_host_tests rudra_adobe_plugin rudra_ofx_fake_engine)
  include(GoogleTest)
  gtest_discover_tests(rudra_adobe_host_tests DISCOVERY_MODE PRE_TEST PROPERTIES RUN_SERIAL ON)   # one window at a time
endif()
