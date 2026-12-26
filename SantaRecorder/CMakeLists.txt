cmake_minimum_required(VERSION 3.21)
project(SantaRecorder VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  add_compile_options(/utf-8 /W3)
endif()

add_library(santacore STATIC src/core/Settings.cpp src/core/Profiles.cpp src/core/Media.cpp)
target_include_directories(santacore PUBLIC src/core)

enable_testing()
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE santacore)
add_test(NAME core COMMAND core_tests)
add_executable(media_tests tests/media_tests.cpp)  # precisa do ffmpeg no PATH
target_link_libraries(media_tests PRIVATE santacore)
add_test(NAME media COMMAND media_tests)

if(WIN32)
  enable_language(RC)
  set(CMAKE_AUTORCC ON)
  find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets)
  add_executable(SantaRecorder WIN32
    src/app/main.cpp src/app/MainWindow.cpp src/app/Pages.cpp src/app/Recorder.cpp
    src/app/Audio.cpp src/app/WinUtil.cpp assets/resources.qrc assets/app.rc)
  target_compile_definitions(SantaRecorder PRIVATE UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00)
  target_link_libraries(SantaRecorder PRIVATE santacore Qt6::Widgets ole32 user32 gdi32 dwmapi pdh psapi advapi32)
endif()
