cmake_minimum_required(VERSION 3.20)
project(vibe_testproject LANGUAGES CXX)

add_library(sample src/sample.cpp src/showcase.cpp src/flow.cpp)
target_include_directories(sample PUBLIC include)
target_compile_features(sample PUBLIC cxx_std_20)

add_executable(sample_demo src/main.cpp)
target_link_libraries(sample_demo PRIVATE sample)
