// A tiny test framework: no dependencies, one file.
//
//   TEST(name) { CHECK(x == 1); CHECK_EQ(a, b); }
//   int main() { return run_all(); }
#pragma once

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace minitest {

struct Case {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<Case>& cases() {
    static std::vector<Case> c;
    return c;
}
inline int& failures_in_current() {
    static int n = 0;
    return n;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) { cases().push_back({name, std::move(fn)}); }
};

inline int run_all() {
    int failed = 0;
    for (auto& c : cases()) {
        failures_in_current() = 0;
        c.fn();
        if (failures_in_current() == 0) {
            std::printf("  ok    %s\n", c.name);
        } else {
            std::printf("  FAIL  %s\n", c.name);
            ++failed;
        }
        std::fflush(stdout);  // if a test crashes, show which one was the last
    }
    std::printf("\n%zu tests, %d failed\n", cases().size(), failed);
    return failed == 0 ? 0 : 1;
}

}  // namespace minitest

#define TEST(name)                                                    \
    static void test_##name();                                        \
    static minitest::Registrar reg_##name(#name, test_##name);        \
    static void test_##name()

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("    %s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond);    \
            ++minitest::failures_in_current();                                   \
        }                                                                        \
    } while (0)

#define CHECK_EQ(a, b)                                                           \
    do {                                                                         \
        if (!((a) == (b))) {                                                     \
            std::printf("    %s:%d: CHECK_EQ(%s, %s)\n", __FILE__, __LINE__, #a, #b); \
            ++minitest::failures_in_current();                                   \
        }                                                                        \
    } while (0)

// Like CHECK, but with a message (std::string) that explains what happened.
#define CHECK_MSG(cond, msg)                                                     \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("    %s:%d: CHECK(%s)\n%s\n", __FILE__, __LINE__, #cond, std::string(msg).c_str()); \
            ++minitest::failures_in_current();                                   \
        }                                                                        \
    } while (0)
