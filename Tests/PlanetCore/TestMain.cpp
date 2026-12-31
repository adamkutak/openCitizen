#include "TestHarness.h"

#include <chrono>
#include <cstdio>

std::vector<TestCase>& testRegistry() {
    static std::vector<TestCase> registry;
    return registry;
}

int gTestFailures = 0;
int gTestChecks = 0;

// core_tests           every test
// core_tests 2/4       the third of four parts (0/4 to 3/4), for Tools/qa/run_core_tests.py, which runs the parts side by side
int main(int argc, char** argv) {
    size_t part = 0, parts = 1;
    if (argc > 1 && (std::sscanf(argv[1], "%zu/%zu", &part, &parts) != 2 || parts == 0 || part >= parts)) {
        std::printf("use: core_tests [part/parts]\n");
        return 2;
    }
    int failedTests = 0;
    size_t ran = 0, index = 0;
    for (const TestCase& test : testRegistry()) {
        if (index++ % parts != part) {
            continue;
        }
        ++ran;
        const auto began = std::chrono::steady_clock::now();
        const int before = gTestFailures;
        test.fn();
        const bool ok = gTestFailures == before;
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        std::printf("%s %s (%.1f s)\n", ok ? "ok  " : "FAIL", test.name, seconds);
        if (!ok) {
            ++failedTests;
        }
    }

    const size_t count = testRegistry().size();
    std::printf("\n%zu of %zu tests, %d checks, %d failed tests\n", ran, count, gTestChecks, failedTests);

    // An empty run is a failure: it means the tests were not linked in.
    if (ran == 0 || gTestChecks == 0) {
        std::printf("no tests ran\n");
        return 2;
    }
    return failedTests == 0 ? 0 : 1;
}
