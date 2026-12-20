# adobe: RUDRA as an After Effects API effect, for After Effects and Premiere Pro (1.5, 20 Dec 2026).
#
# rudra_adobe_pixels (host layouts, the parameters, the render call; no Adobe SDK) is always built and tested. The
# plug-in itself, RUDRA.aex, needs Adobe's After Effects SDK, which Adobe gives to a signed-in Adobe ID under its own
# licence and which is not redistributed here: set RUDRA_AE_SDK_DIR to the unpacked SDK (Examples/Headers,
# Examples/Util, Examples/Resources/PiPLtool.exe) and build with -DRUDRA_BUILD_ADOBE=ON (Windows).
rudra_library(rudra_adobe_pixels SOURCES adobe_pixels.cpp)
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

add_library(rudra_adobe_plugin MODULE plugin.cpp ${_rc})
target_include_directories(rudra_adobe_plugin PRIVATE ${_ae}/Headers ${_ae}/Headers/SP ${_ae}/Headers/Win ${_ae}/Util
                           ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(rudra_adobe_plugin PRIVATE MSWindows WIN32 _WINDOWS RUDRA_VERSION_LABEL="${RUDRA_VERSION_LABEL}")
target_link_libraries(rudra_adobe_plugin PRIVATE $<LINK_ONLY:rudra_adobe_pixels> $<LINK_ONLY:rudra_ofx_process>)
target_include_directories(rudra_adobe_plugin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../ofx)
set_target_properties(rudra_adobe_plugin PROPERTIES OUTPUT_NAME RUDRA SUFFIX ".aex" CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
