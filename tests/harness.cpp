// Harness implementation: registry, case naming, and the expectation helpers.
#include "harness.h"

#include <sstream>

namespace tests {
namespace {

const char*& CurrentCaseRef() {
    static const char* name = "?";
    return name;
}

[[noreturn]] void Fail(const std::string& detail) {
    std::ostringstream stream;
    stream << "[" << CurrentCaseRef() << "] " << detail;
    throw TestFailure(stream.str());
}

std::vector<TestCase>& Registry() {
    static std::vector<TestCase> registry;
    return registry;
}

}  // namespace

void SetCurrentCase(const char* name) { CurrentCaseRef() = name; }

void ExpectTrue(bool condition, const char* what) {
    if (!condition) Fail(std::string(what) + ": expected true");
}

void ExpectEqInt(int actual, int expected, const char* what) {
    if (actual != expected) {
        Fail(std::string(what) + ": got " + std::to_string(actual) + ", want " +
             std::to_string(expected));
    }
}

void ExpectEqUInt(unsigned long long actual, unsigned long long expected, const char* what) {
    if (actual != expected) {
        Fail(std::string(what) + ": got " + std::to_string(actual) + ", want " +
             std::to_string(expected));
    }
}

void ExpectEqStr(const std::string& actual, const std::string& expected, const char* what) {
    if (actual != expected) {
        Fail(std::string(what) + ": got \"" + actual + "\", want \"" + expected + "\"");
    }
}

std::vector<TestCase>& TestRegistry() { return Registry(); }

void RegisterTestCase(const char* name, void (*run)()) {
    Registry().push_back(TestCase{name, run});
}

}  // namespace tests
