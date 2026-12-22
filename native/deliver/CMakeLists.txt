# deliver: what leaves the app. EXR/ACES/OCIO writers and the metadata
# sidecars now (byte-identical ports of rudra/delivery); presets, the ffmpeg
# pipe, QC and the queue follow in Phase 1 steps 8-9 and Phase 4.
rudra_library(rudra_deliver SOURCES src/exr.cpp src/exr_openexr.cpp src/sidecars.cpp src/qc.cpp src/queue.cpp src/master.cpp src/video_master.cpp src/video_encode.cpp src/video_qc.cpp src/sequence_encode.cpp src/shot_grades.cpp src/conform.cpp src/correction_log.cpp src/dolby_vision.cpp)
target_link_libraries(rudra_deliver PUBLIC rudra::rudra_core rudra::rudra_platform PRIVATE nlohmann_json::nlohmann_json)
# Provenance (roadmap 1.3): every master records the build that wrote it.
target_compile_definitions(rudra_deliver PRIVATE RUDRA_VERSION_LABEL="${RUDRA_VERSION_LABEL}"
                           RUDRA_BUILD_COMMIT="${RUDRA_BUILD_COMMIT}")
# 1.2.6 (readiness report, checklist item 8): lossless ZIP EXR for the ACEScg and linear masters; 1.3: ZIPS.
# zlib comes with vcpkg (native/vcpkg.json; Qt and OpenEXR use it too), the system, or since 1.3 a pinned
# copy built with RUDRA (cmake/RudraDeps.cmake). Without it the masters are written uncompressed and a ZIP
# EXR is refused when read.
if(TARGET ZLIB::ZLIB)
  target_link_libraries(rudra_deliver PRIVATE ZLIB::ZLIB)
  target_compile_definitions(rudra_deliver PRIVATE RUDRA_HAVE_ZLIB=1)
else()
  target_compile_definitions(rudra_deliver PRIVATE RUDRA_HAVE_ZLIB=0)
  message(STATUS "zlib not found: EXR masters are written uncompressed")
endif()
# 1.3.2 (28 Nov 2026): every other OpenEXR compression (RLE, PIZ, PXR24, B44, B44A, DWAA, DWAB) through the OpenEXR
# library (cmake/RudraDeps.cmake: the system's or vcpkg's, else a pinned copy built with RUDRA). Without it Deliver
# lists ZIP, ZIPS and None only, and such a file is refused when read, with the reason.
if(TARGET OpenEXR::OpenEXR)
  target_link_libraries(rudra_deliver PRIVATE OpenEXR::OpenEXR)
  target_compile_definitions(rudra_deliver PRIVATE RUDRA_HAVE_OPENEXR=1)
else()
  target_compile_definitions(rudra_deliver PRIVATE RUDRA_HAVE_OPENEXR=0)
  message(STATUS "OpenEXR not found: EXR masters can be ZIP, ZIPS or uncompressed only")
endif()

option(RUDRA_EXPERIMENTAL_G03 "Build the development HEVC filter" OFF)
if(RUDRA_EXPERIMENTAL_G03 AND NOT RUDRA_WITH_OPENCV)
  message(FATAL_ERROR "G03 requires RUDRA_WITH_OPENCV")
endif()
if(RUDRA_WITH_OPENCV)
  target_compile_definitions(rudra_deliver PUBLIC RUDRA_HAVE_GUARDED_HEVC)
  find_package(OpenCV REQUIRED COMPONENTS core imgproc)
  target_link_libraries(rudra_deliver PRIVATE ${OpenCV_LIBS})
  target_include_directories(rudra_deliver SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
  target_sources(rudra_deliver PRIVATE src/guarded_encode.cpp)
endif()
