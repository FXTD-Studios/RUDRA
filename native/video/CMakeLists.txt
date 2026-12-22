# video: the video pipeline (Phase 4), rudra/video.py convert_video in C++.
# Above infer, media and deliver, which it joins; below engine, and free of Qt
# and the GPU, so rudra-native links it as well as the app.
rudra_library(rudra_video SOURCES src/predictor.cpp src/qc.cpp src/convert.cpp src/queue_runner.cpp src/ffmpeg_check.cpp
              src/headroom_baseline.cpp src/headroom_render.cpp src/headroom_source.cpp src/headroom_frames.cpp
              src/headroom_stream.cpp src/headroom_budget.cpp src/headroom_playback.cpp)
target_link_libraries(rudra_video PUBLIC rudra::rudra_infer rudra::rudra_media rudra::rudra_deliver
                      PRIVATE nlohmann_json::nlohmann_json)

option(RUDRA_EXPERIMENTAL_G03 "Build the development HEVC filter" OFF)
if(RUDRA_EXPERIMENTAL_G03)
  if(NOT RUDRA_WITH_OPENCV)
    message(FATAL_ERROR "G03 requires RUDRA_WITH_OPENCV")
  endif()
  find_package(OpenCV REQUIRED COMPONENTS core imgproc)
  target_link_libraries(rudra_video PRIVATE ${OpenCV_LIBS})
  target_include_directories(rudra_video SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
  target_compile_definitions(rudra_video PUBLIC RUDRA_EXPERIMENTAL_G03)
endif()
