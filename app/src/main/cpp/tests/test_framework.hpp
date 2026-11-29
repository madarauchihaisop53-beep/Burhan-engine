// Minimal test framework: no external dependency, so the native suite builds on any
// host with a C++20 compiler.
#pragma once

#include <cmath>
#include <cstdio>
#include <functional>
#include <iostream>
#include <sstream>
#include <filesystem>
#include <string>
#include <vector>

namespace burhan_test {

// Each test owns a scratch directory; wipe it so results never depend on a
// previous run or on another test's leftovers.
inline std::string freshDir(const std::string& path) {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    return path;
}

struct TestCase {
    std::string name;
    std::function<void()> body;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

inline int& failureCount() {
    static int failures = 0;
    return failures;
}

inline std::string& currentTest() {
    static std::string name;
    return name;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> body) {
        registry().push_back(TestCase{name, std::move(body)});
    }
};

inline void fail(const char* file, int line, const std::string& message) {
    ++failureCount();
    std::cout << "  FAIL [" << currentTest() << "] " << file << ":" << line << " - " << message << "\n";
}

template <class A, class B>
void expectEqual(const char* file, int line, const A& expected, const B& actual, const char* expression) {
    if (!(expected == actual)) {
        std::ostringstream os;
        os << expression << " expected=" << expected << " actual=" << actual;
        fail(file, line, os.str());
    }
}

inline void expectNear(const char* file, int line, double expected, double actual, double tolerance,
                       const char* expression) {
    if (std::fabs(expected - actual) > tolerance) {
        std::ostringstream os;
        os << expression << " expected=" << expected << " actual=" << actual << " tol=" << tolerance;
        fail(file, line, os.str());
    }
}

inline int runAll(const std::string& filter = std::string()) {
    std::cout << "Running " << registry().size() << " test cases";
    if (!filter.empty()) {
        std::cout << " (filter: " << filter << ")";
    }
    std::cout << "\n";
    int executed = 0;
    for (auto& test : registry()) {
        if (!filter.empty() && test.name.find(filter) == std::string::npos) {
            continue;
        }
        currentTest() = test.name;
        const int before = failureCount();
        try {
            test.body();
        } catch (const std::exception& error) {
            fail(__FILE__, __LINE__, std::string("uncaught exception: ") + error.what());
        } catch (...) {
            fail(__FILE__, __LINE__, "uncaught non-standard exception");
        }
        ++executed;
        if (failureCount() == before) {
            std::cout << "  ok   " << test.name << "\n";
        }
    }
    std::cout << "\n" << executed << " cases, " << failureCount() << " failures\n";
    return failureCount() == 0 ? 0 : 1;
}

}  // namespace burhan_test

#define BURHAN_TEST_CAT_(a, b) a##b
#define BURHAN_TEST_CAT(a, b) BURHAN_TEST_CAT_(a, b)

#define TEST(name)                                                                    \
    static void BURHAN_TEST_CAT(burhan_test_case_, __LINE__)();                        \
    static ::burhan_test::Registrar BURHAN_TEST_CAT(burhan_test_registrar_, __LINE__)(  \
        #name, BURHAN_TEST_CAT(burhan_test_case_, __LINE__));                          \
    static void BURHAN_TEST_CAT(burhan_test_case_, __LINE__)()

#define EXPECT_TRUE(expr)                                          \
    do {                                                           \
        if (!(expr)) {                                             \
            ::burhan_test::fail(__FILE__, __LINE__, #expr);        \
        }                                                          \
    } while (false)
#define EXPECT_FALSE(expr) EXPECT_TRUE(!(expr))
#define EXPECT_EQ(expected, actual) \
    ::burhan_test::expectEqual(__FILE__, __LINE__, (expected), (actual), #actual)
#define EXPECT_NEAR(expected, actual, tolerance) \
    ::burhan_test::expectNear(__FILE__, __LINE__, (expected), (actual), (tolerance), #actual)
#define EXPECT_STREQ(expected, actual) \
    ::burhan_test::expectEqual<std::string>(__FILE__, __LINE__, (expected), (actual), #actual)
