# The engine alone, without Qt: used by CI on Linux, Windows and macOS.
cmake_minimum_required(VERSION 3.21)
project(SaylineEngineTests LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(CTest)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../engine engine)
include(engine_tests.cmake)
