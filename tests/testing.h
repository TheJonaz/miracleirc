// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// A deliberately small test harness.
//
// libmiracle has no dependencies, and keeping the tests dependency-free too
// means `cmake && make && ctest` works offline on a clean machine with nothing
// but a compiler. The whole thing is under 100 lines; if the suite ever
// outgrows it, the TEST/CHECK macros map onto Catch2 or GoogleTest with a
// header swap and no changes to the test bodies.

#include <cstddef>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace testing {

struct Case {
    std::string name;
    std::function<void()> fn;
};

std::vector<Case>& registry();

struct Registrar {
    Registrar(std::string name, std::function<void()> fn);
};

void reportFailure(const char* file, int line, const std::string& detail);

/// Runs every registered case. Returns the process exit code.
int run();

// --- value rendering for failure messages ---------------------------------

template <typename T>
std::string display(const T& value) {
    std::ostringstream os;
    os << value;
    return os.str();
}

inline std::string display(bool value) {
    return value ? "true" : "false";
}

inline std::string display(const std::string& value) {
    return '"' + value + '"';
}

inline std::string display(std::string_view value) {
    return '"' + std::string(value) + '"';
}

inline std::string display(const char* value) {
    return '"' + std::string(value) + '"';
}

template <typename T>
std::string display(const std::vector<T>& values) {
    std::string out = "[";
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
            out += ", ";
        }
        out += display(values[i]);
    }
    out += ']';
    return out;
}

}  // namespace testing

#define TEST(name)                                                    \
    static void name();                                               \
    static ::testing::Registrar registrar_##name(#name, name);        \
    static void name()

// Both macros are variadic so that a braced initialiser such as
// Params{"#chan", "hi"} survives argument splitting — the preprocessor would
// otherwise read its comma as a macro argument separator.

#define CHECK(...)                                                    \
    do {                                                              \
        if (!(__VA_ARGS__)) {                                         \
            ::testing::reportFailure(__FILE__, __LINE__,              \
                                     std::string("expected: ") + #__VA_ARGS__); \
        }                                                             \
    } while (false)

// Both operands are captured BY VALUE, not by reference. Binding a reference
// here is the natural-looking choice and it is wrong: an argument such as
// `parse(line).params` or `runAt(parseFormatting(s), 0).style` names a member
// of a temporary that dies at the end of the initialising statement, leaving
// the reference dangling before the comparison runs. Copying takes the value
// while the temporary is still alive. It cost three separate rounds of
// use-after-free — two of which only the sanitizer build caught — before it
// was fixed here rather than at each call site.
#define CHECK_EQ(actual, ...)                                         \
    do {                                                              \
        const auto actual_ = (actual);                                \
        const auto expected_ = (__VA_ARGS__);                         \
        if (!(actual_ == expected_)) {                                \
            ::testing::reportFailure(                                 \
                __FILE__, __LINE__,                                   \
                std::string(#actual) + " == " + #__VA_ARGS__ +        \
                    "\n           actual: " + ::testing::display(actual_) + \
                    "\n         expected: " + ::testing::display(expected_)); \
        }                                                             \
    } while (false)
