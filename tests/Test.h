#pragma once

// Minimal self-contained test harness: no external test framework required.

#include <cmath>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace test
{
    struct Case
    {
        const char* name;
        std::function<void()> body;
    };

    inline std::vector<Case>& registry()
    {
        static std::vector<Case> cases;
        return cases;
    }

    struct Registrar
    {
        Registrar(const char* name, std::function<void()> body)
        {
            registry().push_back({name, std::move(body)});
        }
    };

    struct Failure
    {
        std::string message;
    };

    inline int& failures()
    {
        static int count = 0;
        return count;
    }

    inline void fail(const char* file, int line, const std::string& message)
    {
        std::ostringstream text;
        text << file << ':' << line << ": " << message;
        throw Failure{text.str()};
    }
}

#define TEST_CONCAT_INNER(a, b) a##b
#define TEST_CONCAT(a, b) TEST_CONCAT_INNER(a, b)
#define TEST(name)                                                              \
    static void name();                                                         \
    static test::Registrar TEST_CONCAT(name, _registrar)(#name, name);          \
    static void name()

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition))                                                       \
            test::fail(__FILE__, __LINE__, "CHECK(" #condition ") failed");     \
    } while (false)

#define CHECK_NEAR(actual, expected, tolerance)                                 \
    do {                                                                        \
        const double test_a = static_cast<double>(actual);                     \
        const double test_e = static_cast<double>(expected);                   \
        if (!(std::abs(test_a - test_e) <= static_cast<double>(tolerance))) {   \
            std::ostringstream test_text;                                       \
            test_text << #actual " = " << test_a << ", expected " << test_e     \
                      << " +/- " << (tolerance);                                \
            test::fail(__FILE__, __LINE__, test_text.str());                    \
        }                                                                       \
    } while (false)
