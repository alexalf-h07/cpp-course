cmake_minimum_required(VERSION 3.16)
project(jilog LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENABLE_SANITIZERS "Enable ASan and UBSan" OFF)

add_library(jilog
  src/node.cpp
  src/reader.cpp
  src/writer.cpp
)
target_include_directories(jilog PUBLIC include)

if(MSVC)
  target_compile_options(jilog PRIVATE /W4 /utf-8)
  if(ENABLE_SANITIZERS)
    target_compile_options(jilog PRIVATE /fsanitize=address)
  endif()
else()
  target_compile_options(jilog PRIVATE -Wall -Wextra -Wpedantic)
  if(ENABLE_SANITIZERS)
    target_compile_options(jilog PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(jilog PRIVATE -fsanitize=address,undefined)
  endif()
endif()

enable_testing()
add_executable(unit_tests
  tests/test_node.cpp
  tests/test_codec.cpp
)
target_link_libraries(unit_tests PRIVATE jilog)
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