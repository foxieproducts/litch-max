cmake_minimum_required(VERSION 3.20)
project(litch_max VERSION 1.1.0 LANGUAGES C CXX)
# Aggregate terms for the library and the bundled engine sources.
set(LITCH_MAX_LICENSE_EXPRESSION "MPL-2.0 AND MIT AND LicenseRef-micro-Max-Public-Domain")

file(GLOB LITCH_MAX_SOURCES CONFIGURE_DEPENDS "src/*.cpp")
set(MCU_MAX_SOURCES
    vendor/mcu-max/src/mcu-max.c
    vendor/mcu-max/src/mcu-max-position.c
)

add_library(litch_max STATIC ${LITCH_MAX_SOURCES} ${MCU_MAX_SOURCES})
add_library(litch_max::litch_max ALIAS litch_max)
target_compile_features(litch_max PUBLIC cxx_std_17 PRIVATE c_std_11)
# Keep the measured scorer optimization local to its translation unit.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
    set_property(SOURCE src/classic_chess_evaluation.cpp APPEND PROPERTY
        COMPILE_OPTIONS "$<$<NOT:$<CONFIG:Debug>>:-O3>")
elseif(MSVC)
    set_property(SOURCE src/classic_chess_evaluation.cpp APPEND PROPERTY
        COMPILE_OPTIONS "$<$<NOT:$<CONFIG:Debug>>:/O2>")
endif()
set_target_properties(litch_max PROPERTIES C_EXTENSIONS OFF CXX_EXTENSIONS OFF)
target_include_directories(litch_max PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/mcu-max/src"
)

option(LITCH_MAX_BUILD_EXAMPLES "Build the Classic and Duck chess examples" OFF)
if(LITCH_MAX_BUILD_EXAMPLES)
    foreach(variant IN ITEMS classic duck)
        add_executable(example_${variant} "examples/${variant}.cpp")
        target_link_libraries(example_${variant} PRIVATE litch_max::litch_max)
    endforeach()
endif()

# A parent project enabling its own tests should not inherit our host tools.
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    include(CTest)
endif()
if(BUILD_TESTING AND CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    add_executable(test_duck_rook_rank_data tools/duck_rook/generate.cpp)
    target_compile_features(test_duck_rook_rank_data PRIVATE cxx_std_17)
    target_compile_definitions(test_duck_rook_rank_data PRIVATE DUCK_ROOK_VERIFY_PRODUCTION_HEADER=1)
    add_test(NAME duck_rook_rank_data
        COMMAND test_duck_rook_rank_data --check
            "${CMAKE_CURRENT_SOURCE_DIR}/src/duck_rook_rank_data.inc")

    add_executable(test_duck_rook_policy tools/duck_rook/verify.cpp)
    target_link_libraries(test_duck_rook_policy PRIVATE litch_max::litch_max)
    add_test(NAME duck_rook_policy COMMAND test_duck_rook_policy)

    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME nnue_network_embedding
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/nnue/embed_network.py" --check)
        add_test(NAME s3_search_stack_verifier
            COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_s3_search_stack.py")
    endif()

    foreach(suite IN ITEMS
            classic_kpk
            classic_major_piece_conversion
            classic_rust_order
            classic_nnue_incremental
            classic_opening_book
            classic_repetition_key
            classic_rust_endgame
            classic_rust_search
            classic_rust_see
            classic_rust_tt
            classic_search
            classic_tables
            continuous_duck_search
            duck_chess_rules
            duck_metadata_guards
            notation_text
            historical_state)
        add_executable(test_${suite} "test/test_${suite}/test_main.cpp")
        target_link_libraries(test_${suite} PRIVATE litch_max::litch_max)
        add_test(NAME ${suite} COMMAND test_${suite})
    endforeach()
    find_package(Threads QUIET)
    if(Threads_FOUND)
        add_executable(test_classic_parallel test/test_classic_parallel/test_main.cpp test/support/allocation_probe.cpp)
        target_link_libraries(test_classic_parallel PRIVATE litch_max::litch_max Threads::Threads)
        add_test(NAME classic_parallel COMMAND test_classic_parallel)
    endif()
    target_sources(test_classic_nnue_incremental PRIVATE test/support/allocation_probe.cpp)
    target_sources(test_classic_search PRIVATE test/support/allocation_probe.cpp)
    target_sources(test_classic_rust_search PRIVATE test/support/allocation_probe.cpp)
    add_executable(test_classic_rust_stack_boundary
        test/test_classic_rust_search/test_main.cpp
        src/classic_chess_rust_search.cpp
        test/support/allocation_probe.cpp)
    target_compile_definitions(test_classic_rust_stack_boundary PRIVATE LITCH_MAX_TEST_RUST_RECURSION_BYTES=736)
    target_link_libraries(test_classic_rust_stack_boundary PRIVATE litch_max::litch_max)
    add_test(NAME classic_rust_stack_boundary COMMAND test_classic_rust_stack_boundary)

    add_executable(test_classic_nnue_reference test/test_classic_nnue_reference/test_main.cpp)
    target_link_libraries(test_classic_nnue_reference PRIVATE litch_max::litch_max)
    target_include_directories(test_classic_nnue_reference PRIVATE src)
    add_test(NAME classic_nnue_reference COMMAND test_classic_nnue_reference
        "${CMAKE_CURRENT_SOURCE_DIR}/test/test_classic_nnue_reference/production.txt")

    # Compile each vendor suite against the C sources, retaining the upstream
    # platform-hook test's forced configuration independently of the library.
    foreach(suite IN ITEMS
            upstream_fen_castling
            upstream_live_candidates
            upstream_platform_hook
            upstream_query_purity
            upstream_root_candidates
            position_rules)
        add_executable(test_${suite}
            "vendor/mcu-max/tests/test_${suite}.c"
            ${MCU_MAX_SOURCES})
        target_compile_features(test_${suite} PRIVATE c_std_11)
        set_target_properties(test_${suite} PROPERTIES C_EXTENSIONS OFF)
        target_include_directories(test_${suite} PRIVATE vendor/mcu-max/src)
        if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
            target_compile_options(test_${suite} PRIVATE -Wall -Wextra -Werror)
        endif()
        add_test(NAME ${suite} COMMAND test_${suite})
    endforeach()
    set(MCU_MAX_HOOK_CONFIG
        "${CMAKE_CURRENT_SOURCE_DIR}/vendor/mcu-max/tests/test_upstream_platform_hook_config.h")
    if(MSVC)
        target_compile_options(test_upstream_platform_hook PRIVATE "/FI${MCU_MAX_HOOK_CONFIG}")
    else()
        target_compile_options(test_upstream_platform_hook PRIVATE -include "${MCU_MAX_HOOK_CONFIG}")
    endif()
endif()

option(LITCH_MAX_BUILD_GENERATORS "Build the offline knowledge generators" OFF)
if(LITCH_MAX_BUILD_GENERATORS)
    add_executable(litch_max_generate_kpk tools/engine_knowledge/generate_kpk.cpp)
    target_compile_features(litch_max_generate_kpk PRIVATE cxx_std_17)
    add_executable(litch_max_generate_opening_book tools/engine_knowledge/generate_opening_book.cpp)
    target_link_libraries(litch_max_generate_opening_book PRIVATE litch_max::litch_max)
endif()

option(LITCH_MAX_BUILD_PARALLEL_EXAMPLE "Build the opt-in std::thread Classic example" OFF)
if(LITCH_MAX_BUILD_PARALLEL_EXAMPLE)
    find_package(Threads REQUIRED)
    add_executable(example_classic_parallel examples/classic_parallel.cpp)
    target_link_libraries(example_classic_parallel PRIVATE litch_max::litch_max Threads::Threads)
endif()
