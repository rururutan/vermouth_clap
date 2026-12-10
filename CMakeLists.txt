cmake_minimum_required(VERSION 3.24)
project(vermouth_clap LANGUAGES CXX)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(FetchContent)
FetchContent_Declare(clap_sdk URL https://codeload.github.com/free-audio/clap/zip/refs/tags/1.2.6
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE URL_HASH SHA256=29c35cb25ec161194428861d4d705ae8ef8387ef92b230e79659096ed78cfea4 SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(clap_sdk)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_definitions(UNICODE _UNICODE NOMINMAX)
include_directories("${clap_sdk_SOURCE_DIR}/include")
add_library(vermouth SHARED
  src/win32/dllmain.cpp
  src/win32/vermouth.def
  src/vermouth/claphost.cpp
)
target_include_directories(vermouth PRIVATE src/vermouth)
option(VERMOUTH_BUILD_TESTS "Build DLL integration test" OFF)
if(VERMOUTH_BUILD_TESTS)
  enable_testing()
  add_library(test_instrument MODULE tests/instrument.cpp)
  set_target_properties(test_instrument PROPERTIES SUFFIX ".clap")
  add_executable(hosttest tests/hosttest.cpp)
  add_test(NAME vermouth_abi COMMAND hosttest "$<TARGET_FILE:vermouth>" "$<TARGET_FILE:test_instrument>")
endif()


