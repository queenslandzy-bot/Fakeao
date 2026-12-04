cmake_minimum_required(VERSION 3.18)
project(fakeao CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

add_library(fakeao SHARED src/fakeao.cpp)
target_link_libraries(fakeao PRIVATE EGL GLESv2 log dl)
