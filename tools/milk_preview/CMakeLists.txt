# SPDX-License-Identifier: GPL-3.0-or-later
# Standalone opt-in developer tool. Not included in Deckboy's product build.
cmake_minimum_required(VERSION 3.27)
project(DeckboyMilkPreview LANGUAGES CXX)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "Experimental preview currently tested on Linux EGL/GLES only")
endif()
find_package(projectM4 4.1.8 EXACT CONFIG REQUIRED)
find_package(OpenGL REQUIRED COMPONENTS EGL GLES3)
add_executable(milk-preview-helper helper.cpp)
target_compile_features(milk-preview-helper PRIVATE cxx_std_20)
target_link_libraries(milk-preview-helper PRIVATE libprojectM::projectM OpenGL::EGL OpenGL::GLES3)
include(CTest)
if(BUILD_TESTING)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_test(NAME milk-preview-ipc COMMAND Python3::Interpreter
    "${CMAKE_CURRENT_SOURCE_DIR}/check_preview.py" --helper "$<TARGET_FILE:milk-preview-helper>")
  set_tests_properties(milk-preview-ipc PROPERTIES TIMEOUT 80)
endif()
