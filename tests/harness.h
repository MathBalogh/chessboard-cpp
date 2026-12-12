#ifndef CHESSBOARD_TEST_HARNESS_H_
#define CHESSBOARD_TEST_HARNESS_H_

#include <stdexcept>
#include <string>
#include <vector>

namespace tests {

// Thrown by the expectation helpers below when a case does not hold. The
// runner catches it, reports the failure, and keeps going so a single run
// surfaces every broken case rather than stopping at the first.
class TestFailure : public std::runtime_error {
   public:
    explicit TestFailure(const std::string& message)
        : std::runtime_error(message) {}
};

// Expectation helpers. Each throws TestFailure with the current case name
// attached; test bodies stay linear and readable.
void ExpectTrue(bool condition, const char* what);
void ExpectEqInt(int actual, int expected, const char* what);
void ExpectEqUInt(unsigned long long actual, unsigned long long expected, const char* what);
void ExpectEqStr(const std::string& actual, const std::string& expected, const char* what);

// Sets the case name used in failure messages. Called by the runner before
// each invocation; not intended for test bodies.
void SetCurrentCase(const char* name);

// One registered case: a label and the function that runs it.
struct TestCase {
    const char* name;
    void (*run)();
};

// The registry itself, owned by the runner. Exposed for test_main.cpp only.
std::vector<TestCase>& TestRegistry();

// Registers a named case with the runner. Used by the CHESSBOARD_TEST macro
// so each test file can declare its cases without touching main().
void RegisterTestCase(const char* name, void (*run)());

// A self-registering test case. Constructing one at namespace scope pushes
// the case onto the runner's list before main() begins.
struct Registration {
    Registration(const char* name, void (*run)()) {
        RegisterTestCase(name, run);
    }
};

}  // namespace tests

// Declares and registers one test case. The function body follows the macro
// invocation; `name` becomes both the registered label and the function's
// identifier.
#define CHESSBOARD_TEST(name)                                     \
    static void name();                                           \
    const ::tests::Registration cb_reg_##name(#name, &name);      \
    static void name()

#endif  // CHESSBOARD_TEST_HARNESS_H_
