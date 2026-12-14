cmake_minimum_required(VERSION 3.16)
project(lablog LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENABLE_SANITIZERS "Enable ASan and UBSan" OFF)

add_library(lablog
  src/checksum.cpp
  src/io_util.cpp
  src/logger.cpp
)
target_include_directories(lablog PUBLIC include)

if(MSVC)
  target_compile_options(lablog PRIVATE /W4 /utf-8)
  if(ENABLE_SANITIZERS)
    target_compile_options(lablog PRIVATE /fsanitize=address)
  endif()
else()
  target_compile_options(lablog PRIVATE -Wall -Wextra -Wpedantic)
  if(ENABLE_SANITIZERS)
    target_compile_options(lablog PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(lablog PRIVATE -fsanitize=address,undefined)
  endif()
endif()

enable_testing()
add_executable(unit_tests
  tests/test_checksum.cpp
  tests/test_journal.cpp
)
target_link_libraries(unit_tests PRIVATE lablog)
target_include_directories(unit_tests PRIVATE third_party)

if(MSVC)
  target_compile_options(unit_tests PRIVATE /W4 /utf-8)
  if(ENABLE_SANITIZERS)
    target_compile_options(unit_tests PRIVATE /fsanitize=address)
  endif()
else()
  target_compile_options(unit_tests PRIVATE -Wall -Wextra -Wpedantic)
  if(ENABLE_SANITIZERS)
    target_compile_options(unit_tests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(unit_tests PRIVATE -fsanitize=address,undefined)
  endif()
endif()

add_test(NAME unit_tests COMMAND unit_tests)