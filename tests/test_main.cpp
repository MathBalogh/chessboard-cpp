// Entry point for the chessboard-cpp regression suite.
//
// Each registered case runs in isolation: a TestFailure from any expectation
// helper is caught here, reported as FAIL, and the run continues so one pass
// surfaces every broken case. The process exits nonzero if anything failed.

#include <exception>
#include <iostream>
#include <string>

#include "harness.h"

namespace {

int RunAll(int argc, char** argv) {
    // Optional substring filter: `chessboard_tests san` runs only cases whose
    // name contains "san". Used by the per-group CTest registrations so a
    // failure names the area instead of the whole suite.
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int failures = 0;
    int ran = 0;
    for (const tests::TestCase& test : tests::TestRegistry()) {
        if (filter != nullptr && std::string(test.name).find(filter) == std::string::npos) {
            continue;
        }
        ++ran;
        tests::SetCurrentCase(test.name);
        try {
            test.run();
            std::cout << "ok   " << test.name << "\n";
        } catch (const tests::TestFailure& failure) {
            std::cerr << "FAIL " << failure.what() << "\n";
            ++failures;
        } catch (const std::exception& error) {
            std::cerr << "ERROR " << test.name << ": " << error.what() << "\n";
            ++failures;
        }
    }
    std::cout << "\n";
    if (ran == 0) {
        std::cerr << "no tests matched filter '" << (filter ? filter : "") << "'\n";
        return 1;
    }
    if (failures == 0) {
        std::cout << "all " << ran << " test(s) passed\n";
        return 0;
    }
    std::cout << failures << " test(s) failed\n";
    return 1;
}

}  // namespace

int main(int argc, char** argv) { return RunAll(argc, argv); }
