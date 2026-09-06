// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/casemap.h"

namespace miracle {

CaseMapping caseMappingFromName(std::string_view name) noexcept {
    if (name == "ascii") {
        return CaseMapping::Ascii;
    }
    if (name == "rfc1459-strict") {
        return CaseMapping::StrictRfc1459;
    }
    // Includes "rfc1459" and anything unrecognised: the protocol default.
    return CaseMapping::Rfc1459;
}

std::string_view caseMappingName(CaseMapping mapping) noexcept {
    switch (mapping) {
        case CaseMapping::Ascii: return "ascii";
        case CaseMapping::Rfc1459: return "rfc1459";
        case CaseMapping::StrictRfc1459: return "rfc1459-strict";
    }
    return "rfc1459";
}

char foldChar(char c, CaseMapping mapping) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    switch (mapping) {
        case CaseMapping::Ascii:
            return c;
        case CaseMapping::StrictRfc1459:
            // [ \ ] are the upper-case forms of { | }.
            if (c == '[') return '{';
            if (c == ']') return '}';
            if (c == '\\') return '|';
            return c;
        case CaseMapping::Rfc1459:
            if (c == '[') return '{';
            if (c == ']') return '}';
            if (c == '\\') return '|';
            if (c == '~') return '^';
            return c;
    }
    return c;
}

std::string fold(std::string_view text, CaseMapping mapping) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        out.push_back(foldChar(c, mapping));
    }
    return out;
}

bool iequals(std::string_view a, std::string_view b, CaseMapping mapping) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (foldChar(a[i], mapping) != foldChar(b[i], mapping)) {
            return false;
        }
    }
    return true;
}

}  // namespace miracle
