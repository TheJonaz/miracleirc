// SPDX-License-Identifier: GPL-3.0-or-later

#include "testing.h"

#include <iostream>

namespace testing {
namespace {

int g_failuresInCase = 0;

}  // namespace

std::vector<Case>& registry() {
    static std::vector<Case> cases;
    return cases;
}

Registrar::Registrar(std::string name, std::function<void()> fn) {
    registry().push_back(Case{std::move(name), std::move(fn)});
}

void reportFailure(const char* file, int line, const std::string& detail) {
    ++g_failuresInCase;
    std::cout << "    " << file << ':' << line << ": " << detail << '\n';
}

int run() {
    std::size_t passed = 0;
    std::vector<std::string> failed;

    for (const Case& testCase : registry()) {
        g_failuresInCase = 0;
        testCase.fn();
        if (g_failuresInCase == 0) {
            ++passed;
        } else {
            std::cout << "  FAIL  " << testCase.name << '\n';
            failed.push_back(testCase.name);
        }
    }

    std::cout << '\n'
              << passed << " passed, " << failed.size() << " failed, " << registry().size()
              << " total\n";

    if (!failed.empty()) {
        std::cout << "\nfailing cases:\n";
        for (const std::string& name : failed) {
            std::cout << "  - " << name << '\n';
        }
        return 1;
    }
    return 0;
}

}  // namespace testing

int main() {
    return testing::run();
}
