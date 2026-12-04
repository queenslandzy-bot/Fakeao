cmake_minimum_required(VERSION 3.18)
project(fakeao CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

include(FetchContent)
set(DOBBY_GENERATE_SHARED OFF CACHE BOOL "" FORCE)
set(DOBBY_DEBUG OFF CACHE BOOL "" FORCE)
FetchContent_Declare(dobby
  GIT_REPOSITORY https://github.com/jmpews/Dobby.git
  GIT_TAG master)
FetchContent_MakeAvailable(dobby)

add_library(fakeao SHARED src/fakeao.cpp)
target_include_directories(fakeao PRIVATE ${dobby_SOURCE_DIR}/include)
target_link_libraries(fakeao PRIVATE dobby EGL GLESv2 log dl)
