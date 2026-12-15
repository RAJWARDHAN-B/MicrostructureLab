cmake_minimum_required(VERSION 3.25)

project(MicrostructureLab LANGUAGES CXX)

include(CTest)
include(FetchContent)

set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.14.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(googletest)

set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    googlebenchmark
    GIT_REPOSITORY https://github.com/google/benchmark.git
    GIT_TAG v1.8.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(googlebenchmark)

add_library(mlab_project_options INTERFACE)
target_include_directories(mlab_project_options INTERFACE "${PROJECT_SOURCE_DIR}/include")
target_compile_features(mlab_project_options INTERFACE cxx_std_20)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(mlab_project_options INTERFACE
        -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror
    )
endif()

if(BUILD_TESTING)
    if(NOT EMSCRIPTEN)
        find_package(Threads REQUIRED)
        add_executable(spsc_ring_test tests/unit/spsc_ring_test.cpp)
        target_link_libraries(spsc_ring_test PRIVATE mlab_project_options Threads::Threads)
        add_test(NAME spsc_ring_test COMMAND spsc_ring_test)
        set_tests_properties(spsc_ring_test PROPERTIES TIMEOUT 60)
    endif()

    add_executable(book_primitives_test tests/unit/book_primitives_test.cpp)
    target_link_libraries(book_primitives_test PRIVATE mlab_project_options)
    add_test(NAME book_primitives_test COMMAND book_primitives_test)

    add_executable(reference_book_test tests/unit/reference_book_test.cpp)
    target_link_libraries(reference_book_test PRIVATE mlab_project_options)
    add_test(NAME reference_book_test COMMAND reference_book_test)

    add_executable(price_ladder_test tests/unit/price_ladder_test.cpp)
    target_link_libraries(price_ladder_test PRIVATE mlab_project_options)
    add_test(NAME price_ladder_test COMMAND price_ladder_test)

    add_executable(order_index_test tests/unit/order_index_test.cpp)
    target_link_libraries(order_index_test PRIVATE mlab_project_options)
    add_test(NAME order_index_test COMMAND order_index_test)

    add_executable(order_book_test tests/unit/order_book_test.cpp)
    target_link_libraries(order_book_test PRIVATE mlab_project_options)
    add_test(NAME order_book_test COMMAND order_book_test)

    add_executable(order_book_alloc_test tests/unit/order_book_alloc_test.cpp)
    target_link_libraries(order_book_alloc_test PRIVATE mlab_project_options)
    add_test(NAME order_book_alloc_test COMMAND order_book_alloc_test)

    add_executable(order_book_differential_test
        tests/differential/order_book_differential_test.cpp
    )
    target_link_libraries(order_book_differential_test PRIVATE mlab_project_options)
    add_test(
        NAME order_book_differential_test
        COMMAND order_book_differential_test --seed 12648430 --operations 50000
            --dump-interval 1000
    )
    set_tests_properties(order_book_differential_test PROPERTIES TIMEOUT 120)

    add_executable(matching_engine_test tests/unit/matching_engine_test.cpp)
    target_link_libraries(matching_engine_test PRIVATE mlab_project_options)
    add_test(NAME matching_engine_test COMMAND matching_engine_test)

    add_executable(matching_engine_differential_test
        tests/differential/matching_engine_differential_test.cpp
    )
    target_link_libraries(matching_engine_differential_test PRIVATE mlab_project_options)
    add_test(
        NAME matching_engine_differential_test
        COMMAND matching_engine_differential_test --seed 12648430 --operations 50000
            --dump-interval 1000
    )
    set_tests_properties(matching_engine_differential_test PROPERTIES TIMEOUT 120)

    add_executable(itch_parser_test tests/unit/itch_parser_test.cpp)
    target_link_libraries(itch_parser_test PRIVATE mlab_project_options)
    add_test(NAME itch_parser_test COMMAND itch_parser_test)

    add_executable(core_smoke_test tests/unit/core_smoke_test.cpp)
    target_link_libraries(core_smoke_test PRIVATE mlab_project_options GTest::gtest_main)
    include(GoogleTest)
    gtest_discover_tests(core_smoke_test)
endif()

if(UNIX)
    add_executable(mlab-replay apps/mlab_replay.cpp)
    target_link_libraries(mlab-replay PRIVATE mlab_project_options)
endif()

add_executable(mlab-gen apps/mlab_gen.cpp)
target_link_libraries(mlab-gen PRIVATE mlab_project_options)

if(BUILD_TESTING AND TARGET mlab-replay)
    add_test(
        NAME itch_cli_test
        COMMAND "${CMAKE_COMMAND}" "-DGEN=$<TARGET_FILE:mlab-gen>"
            "-DREPLAY=$<TARGET_FILE:mlab-replay>" -P "${PROJECT_SOURCE_DIR}/tests/itch_cli_test.cmake"
    )
endif()

add_executable(mlab_smoke_bench bench/smoke_bench.cpp)
target_link_libraries(mlab_smoke_bench PRIVATE mlab_project_options benchmark::benchmark_main)

add_executable(mlab_book_bench bench/book_bench.cpp)
target_link_libraries(mlab_book_bench PRIVATE mlab_project_options benchmark::benchmark_main)

add_executable(mlab_matching_bench bench/matching_bench.cpp)
target_link_libraries(mlab_matching_bench PRIVATE mlab_project_options benchmark::benchmark_main)

add_executable(mlab_itch_bench bench/itch_parser_bench.cpp)
target_link_libraries(mlab_itch_bench PRIVATE mlab_project_options benchmark::benchmark_main)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Threads REQUIRED)
    add_executable(mlab_spsc_bench bench/spsc_ring_bench.cpp)
    target_link_libraries(mlab_spsc_bench PRIVATE mlab_project_options benchmark::benchmark_main Threads::Threads)
endif()

option(MLAB_BUILD_FUZZERS "Build Clang libFuzzer targets" OFF)
if(MLAB_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "MLAB_BUILD_FUZZERS requires Clang with libFuzzer support")
    endif()
    add_executable(itch_parser_fuzz fuzz/itch_parser_fuzz.cpp)
    target_link_libraries(itch_parser_fuzz PRIVATE mlab_project_options)
    target_compile_options(itch_parser_fuzz PRIVATE -fsanitize=fuzzer,address,undefined
        -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
    target_link_options(itch_parser_fuzz PRIVATE -fsanitize=fuzzer,address,undefined)
endif()