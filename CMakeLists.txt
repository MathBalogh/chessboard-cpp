# chessboard-cpp: chess engine fundamentals as a dependency-free static library.
cmake_minimum_required(VERSION 3.20)
project(chessboard VERSION 1.0.0 LANGUAGES CXX DESCRIPTION "Low-memory, high-speed chess engine fundamentals")
include(CMakePackageConfigHelpers)
include(GNUInstallDirs)

# Default to a release build when no CMAKE_BUILD_TYPE was given. An empty
# build type adds no optimization flags at all, which silently makes the bit
# tables and move generation look far slower than they are.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING
        "Build type (none Debug/RelWithDebInfo/Release for this project)"
        FORCE)
endif()

# IDE integration
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Require C++20
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Layout:
#   include/chessboard/core/   value types, bitboards, Position (public API)
#   src/core/                  implementation + generated PDEP/PEXT tables
set(CHESSBOARD_SOURCES
    src/core/bitboard.cpp
    src/core/board.cpp
    src/core/fen.cpp
    src/core/san.cpp
    src/core/types.cpp
)
set(CHESSBOARD_HEADERS
    include/chessboard/core/bitboard.hpp
    include/chessboard/core/bitops.hpp
    include/chessboard/core/board.hpp
    include/chessboard/core/move.hpp
    include/chessboard/core/pst.hpp
    include/chessboard/core/types.hpp
)

# Warnings are errors, exactly as in direct-c: the codebase is small enough to
# hold this standard, and it keeps latent defects from accumulating silently.
if(MSVC)
    set(CHESSBOARD_WARN_FLAGS /W4 /WX)
else()
    set(CHESSBOARD_WARN_FLAGS -Wall -Wextra -Werror)
endif()

add_library(chessboard STATIC ${CHESSBOARD_SOURCES} ${CHESSBOARD_HEADERS})
target_include_directories(chessboard PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_options(chessboard PRIVATE ${CHESSBOARD_WARN_FLAGS})

# Namespaced alias so parent projects can write chessboard::chessboard.
add_library(chessboard::chessboard ALIAS chessboard)

# Propagate the language requirement through the target itself, not just the
# directory-scope CMAKE_CXX_STANDARD above: an add_subdirectory consumer must
# get C++20 on its own translation units without setting anything.
target_compile_features(chessboard PUBLIC cxx_std_20)

# --- Regression suite -------------------------------------------------------
# A single test binary with a self-registering harness (tests/harness.h),
# registered with CTest: `ctest` from the build directory runs everything.
# Off by default so `add_subdirectory` consumers do not pay for tests; the
# project's own builds turn it on.
option(CHESSBOARD_BUILD_TESTS "Build the chessboard regression suite" OFF)

if(CHESSBOARD_BUILD_TESTS)
enable_testing()

set(CHESSBOARD_TEST_SOURCES
    tests/harness.cpp
    tests/test_main.cpp
    tests/perft.cpp
    tests/zobrist_fen.cpp
    tests/make_unmake.cpp
    tests/san.cpp
    tests/see.cpp
    tests/api_surface.cpp
    tests/check_filter.cpp
    tests/repetition.cpp
)
set(CHESSBOARD_TEST_HEADERS
    tests/harness.h
)

add_executable(chessboard_tests ${CHESSBOARD_TEST_SOURCES} ${CHESSBOARD_TEST_HEADERS})
target_link_libraries(chessboard_tests PRIVATE chessboard)
target_compile_options(chessboard_tests PRIVATE ${CHESSBOARD_WARN_FLAGS})
add_dependencies(chessboard_tests chessboard)

# One CTest entry per area so `ctest -R san` runs just SAN, and a CI log names
# the failing group instead of the whole suite. Filters are substrings matched
# against registered case names (see tests/test_main.cpp); every group prefix
# is unique to its file, and the catch-all keeps `ctest` with no filter equal
# to running everything exactly once.
add_test(NAME all      COMMAND chessboard_tests)
add_test(NAME perft    COMMAND chessboard_tests perft)
add_test(NAME zobrist  COMMAND chessboard_tests zobrist)
add_test(NAME fen      COMMAND chessboard_tests fen_)
add_test(NAME makeunmake COMMAND chessboard_tests make_unmake)
add_test(NAME san      COMMAND chessboard_tests san_)
add_test(NAME see      COMMAND chessboard_tests see_)
add_test(NAME apifeature COMMAND chessboard_tests api_surface)
add_test(NAME checkfilter COMMAND chessboard_tests check_)
add_test(NAME repetition COMMAND chessboard_tests repetition_)
endif()

# --- Install / package config -------------------------------------------------
# `cmake --install build --prefix <dir>` places the static library and public
# headers, and generates a minimal chessboardConfig.cmake so downstream finds
# the package with find_package(chessboard). Tests and tools are never
# installed.
install(TARGETS chessboard
    EXPORT chessboardTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    PUBLIC_HEADER DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/chessboard/core")
install(DIRECTORY include/chessboard DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT chessboardTargets
    FILE chessboardTargets.cmake
    NAMESPACE chessboard::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/chessboard)

write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/chessboardConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/chessboardConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/chessboardConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/chessboard
    NO_SET_AND_CHECK_MACRO
    NO_CHECK_REQUIRED_COMPONENTS_MACRO)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/chessboardConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/chessboardConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/chessboard)

# --- Table generator ----------------------------------------------------------
# Regenerates src/core/bitboard_tables.inc from geometry (no magic constants).
# Built only on request: `cmake --build build --target gen_bitboard_tables`.
option(CHESSBOARD_BUILD_TOOLS "Build maintenance tools" OFF)
if(CHESSBOARD_BUILD_TOOLS)
    add_executable(gen_bitboard_tables tools/gen_bitboard_tables.cpp)
    set_target_properties(gen_bitboard_tables PROPERTIES
        CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
    target_compile_options(gen_bitboard_tables PRIVATE ${CHESSBOARD_WARN_FLAGS})

    # Throughput benchmark (see tools/bench.cpp for what it measures). It
    # self-verifies perft counts and exits nonzero on mismatch, so registering
    # it as a CTest test doubles as a cross-check on any machine that runs it.
    add_executable(bench tools/bench.cpp)
    target_link_libraries(bench PRIVATE chessboard)
    target_compile_options(bench PRIVATE ${CHESSBOARD_WARN_FLAGS})
    add_test(NAME bench_throughput COMMAND bench)

    # Example programs (examples/): small, runnable integrations of the API.
    add_executable(rogue_move examples/rogue_move.cpp)
    target_link_libraries(rogue_move PRIVATE chessboard)
    target_compile_options(rogue_move PRIVATE ${CHESSBOARD_WARN_FLAGS})
    add_executable(tree_search examples/tree_search.cpp)
    target_link_libraries(tree_search PRIVATE chessboard)
    target_compile_options(tree_search PRIVATE ${CHESSBOARD_WARN_FLAGS})
endif()

# Locate clang tidy
find_program(CLANG_TIDY_EXE NAMES "clang-tidy")
if(CLANG_TIDY_EXE)
    set(CMAKE_CXX_CLANG_TIDY "${CLANG_TIDY_EXE}")
else()
    message(NOTICE "clang-tidy not found")
endif()

# Formatting / lint helper targets (direct-c conventions).
set(ALL_FORMAT_FILES ${CHESSBOARD_SOURCES} ${CHESSBOARD_HEADERS} ${CHESSBOARD_TEST_SOURCES} ${CHESSBOARD_TEST_HEADERS})
if (ALL_FORMAT_FILES)
    find_program(CLANG_FORMAT_EXE NAMES "clang-format")
    if (CLANG_FORMAT_EXE)
        add_custom_target(clang-format
            COMMAND ${CLANG_FORMAT_EXE} -i -style=file ${ALL_FORMAT_FILES}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Formatting C++ source and header files with clang-format..."
        )
    else()
        message(NOTICE "clang-format not found")
    endif()

    if(CLANG_TIDY_EXE)
        add_custom_target(tidy-fix
            COMMAND ${CLANG_TIDY_EXE} -p ${CMAKE_BINARY_DIR} --fix --format-style=file ${ALL_FORMAT_FILES}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Running clang-tidy with --fix..."
        )
    endif()

    # Guarantee tidy-fix finishes before clang-format starts
    if(TARGET tidy-fix AND TARGET clang-format)
        add_dependencies(clang-format tidy-fix)
    endif()

    # Runs clang-tidy first, then clang-format
    add_custom_target(lint)
    if(TARGET tidy-fix)
        add_dependencies(lint tidy-fix)
    endif()
    if(TARGET clang-format)
        add_dependencies(lint clang-format)
    endif()
endif()
