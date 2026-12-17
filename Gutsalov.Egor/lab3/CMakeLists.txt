cmake_minimum_required(VERSION 3.20)
project(lab3 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(THREADS_PREFER_PTHREAD_FLAG ON)

include(cmake/BuildOptions.cmake)
find_package(Threads REQUIRED)

add_library(lab3_core STATIC src/stacks.cpp)
target_include_directories(lab3_core PUBLIC include)
target_link_libraries(lab3_core PUBLIC lab3_build_options Threads::Threads)

add_executable(lab3 src/main.cpp src/benchmark.cpp)
target_link_libraries(lab3 PRIVATE lab3_core)
set_target_properties(lab3 PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

if(ENABLE_TESTING)
  enable_testing()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_subdirectory(tests)
endif()
