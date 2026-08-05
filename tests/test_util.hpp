// test_util.hpp — a 30-line assert-based test harness (no external deps).
#pragma once
#include <cstdio>
#include <cstdlib>

namespace test {
inline int& failures() { static int f = 0; return f; }
inline int& checks()   { static int c = 0; return c; }
} // namespace test

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++::test::checks();                                                    \
        if (!(cond)) {                                                         \
            ++::test::failures();                                              \
            std::printf("  FAIL %s:%d  CHECK(%s)\n", __FILE__, __LINE__, #cond); \
        }                                                                      \
    } while (0)

#define CHECK_EQ(a, b)                                                         \
    do {                                                                       \
        ++::test::checks();                                                    \
        auto _va = (a); auto _vb = (b);                                        \
        if (!(_va == _vb)) {                                                   \
            ++::test::failures();                                              \
            std::printf("  FAIL %s:%d  CHECK_EQ(%s, %s)  [%lld != %lld]\n",    \
                        __FILE__, __LINE__, #a, #b,                            \
                        (long long)_va, (long long)_vb);                       \
        }                                                                      \
    } while (0)

#define RUN(fn)                                                                \
    do {                                                                       \
        std::printf("[ RUN ] %s\n", #fn);                                      \
        int before = ::test::failures();                                       \
        fn();                                                                  \
        std::printf("[ %s ] %s\n",                                            \
                    ::test::failures() == before ? " OK " : "FAIL", #fn);      \
    } while (0)
