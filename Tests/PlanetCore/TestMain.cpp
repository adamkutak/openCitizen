#include "TestHarness.h"

std::vector<TestCase>& testRegistry() {
    static std::vector<TestCase> registry;
    return registry;
}

int gTestFailures = 0;
int gTestChecks = 0;

int main() {
    int failedTests = 0;
    for (const TestCase& test : testRegistry()) {
        const int before = gTestFailures;
        test.fn();
        const bool ok = gTestFailures == before;
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", test.name);
        if (!ok) {
            ++failedTests;
        }
    }

    const size_t count = testRegistry().size();
    std::printf("\n%zu tests, %d checks, %d failed tests\n", count, gTestChecks, failedTests);

    // An empty run is a failure: it means the tests were not linked in.
    if (count == 0 || gTestChecks == 0) {
        std::printf("no tests ran\n");
        return 2;
    }
    return failedTests == 0 ? 0 : 1;
}
