cmake_minimum_required(VERSION 3.25)
project(memscope VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# One at a time: with GCC 13 the two together run hundreds of times slower than either alone.
set(MEMSCOPE_SANITIZE "" CACHE STRING "Sanitizer to build with: address, undefined or empty")

add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "Memory capture needs Linux. On a Mac, run scripts/vm-check.sh.")
endif()

find_package(GTest REQUIRED)
find_package(Threads REQUIRED)
find_package(nlohmann_json REQUIRED)

# A captured program must stay ordinary: sanitizers would fill it with bookkeeping memory.
add_executable(known_memory tests/fixtures/known_memory.cpp)
target_link_libraries(known_memory PRIVATE Threads::Threads)

if(MEMSCOPE_SANITIZE)
    add_compile_options(-fsanitize=${MEMSCOPE_SANITIZE} -fno-sanitize-recover=all)
    add_link_options(-fsanitize=${MEMSCOPE_SANITIZE})
endif()

add_library(memscope_compression
    src/analysis/page_analyzer.cpp
    src/compression/bdi.cpp
    src/compression/bit_stream.cpp
    src/compression/fpc.cpp
    src/compression/zero_page.cpp)
target_include_directories(memscope_compression PUBLIC include)

add_library(memscope_capture
    src/linux/child_process.cpp
    src/linux/memory_mapping.cpp
    src/linux/memory_reader.cpp
    src/linux/page_capture.cpp
    src/linux/pagemap.cpp)
target_include_directories(memscope_capture PUBLIC include)

add_executable(memscope src/cli/main.cpp src/cli/options.cpp src/reporting/run_report.cpp)
target_link_libraries(memscope PRIVATE
    memscope_capture memscope_compression nlohmann_json::nlohmann_json)
target_compile_definitions(memscope PRIVATE MEMSCOPE_VERSION="${PROJECT_VERSION}")

enable_testing()
include(GoogleTest)
foreach(name bdi_test capture_test cli_test compression_test fpc_test page_analyzer_test page_capture_test)
    add_executable(${name} tests/${name}.cpp)
    target_link_libraries(${name} PRIVATE
        memscope_capture memscope_compression nlohmann_json::nlohmann_json GTest::gtest_main)
    target_compile_definitions(${name} PRIVATE
        KNOWN_MEMORY_PATH="$<TARGET_FILE:known_memory>" MEMSCOPE_PATH="$<TARGET_FILE:memscope>")
    add_dependencies(${name} known_memory memscope)
    gtest_discover_tests(${name} PROPERTIES TIMEOUT 60)
endforeach()
