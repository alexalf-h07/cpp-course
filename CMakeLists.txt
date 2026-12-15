cmake_minimum_required(VERSION 3.16)
project(wavebench LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENABLE_ASAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(ENABLE_TSAN "Enable ThreadSanitizer (Clang/GCC)" OFF)

find_package(Threads REQUIRED)

add_library(wavebench
  src/scheme.cpp
  src/snapshot.cpp
  src/bench.cpp
)
target_include_directories(wavebench PUBLIC include)
target_link_libraries(wavebench PUBLIC Threads::Threads)

function(apply_wavebench_flags target_name)
  if(MSVC)
    target_compile_options(${target_name} PRIVATE /W4 /utf-8)
    if(ENABLE_ASAN)
      target_compile_options(${target_name} PRIVATE /fsanitize=address)
    endif()
  else()
    target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
    if(ENABLE_ASAN)
      target_compile_options(${target_name} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
      target_link_options(${target_name} PRIVATE -fsanitize=address,undefined)
    elseif(ENABLE_TSAN)
      target_compile_options(${target_name} PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
      target_link_options(${target_name} PRIVATE -fsanitize=thread)
    endif()
  endif()
endfunction()

apply_wavebench_flags(wavebench)

enable_testing()
add_executable(unit_tests
  tests/test_scheme.cpp
  tests/test_parallel.cpp
)
target_link_libraries(unit_tests PRIVATE wavebench)
target_include_directories(unit_tests PRIVATE third_party)
apply_wavebench_flags(unit_tests)

add_test(NAME unit_tests COMMAND unit_tests)