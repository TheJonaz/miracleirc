// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Glue between the generic harness in testing.h and libmircale's own types,
// so that CHECK_EQ can print a ParseError or a Prefix when a case fails.

#include <string>
#include <vector>

#include "mircale/casemap.h"
#include "mircale/isupport.h"
#include "mircale/linkify.h"
#include "mircale/parser.h"
#include "testing.h"

namespace testing {

inline std::string display(mircale::ParseError error) {
    return std::string(mircale::describe(error));
}

inline std::string display(mircale::CaseMapping mapping) {
    return std::string(mircale::caseMappingName(mapping));
}

inline std::string display(mircale::ChanModes::Kind kind) {
    switch (kind) {
        case mircale::ChanModes::Kind::List: return "List";
        case mircale::ChanModes::Kind::Param: return "Param";
        case mircale::ChanModes::Kind::ParamOnSet: return "ParamOnSet";
        case mircale::ChanModes::Kind::Flag: return "Flag";
        case mircale::ChanModes::Kind::Unknown: return "Unknown";
    }
    return "?";
}

inline std::string display(mircale::LinkKind kind) {
    switch (kind) {
        case mircale::LinkKind::Url: return "Url";
        case mircale::LinkKind::Channel: return "Channel";
        case mircale::LinkKind::Email: return "Email";
        case mircale::LinkKind::Nick: return "Nick";
    }
    return "?";
}

inline std::string display(const mircale::Prefix& prefix) {
    return prefix.empty() ? "<none>" : '"' + prefix.str() + '"';
}

}  // namespace testing

using Params = std::vector<std::string>;

/// Parses a line that the case expects to be well-formed, reporting a failure
/// rather than returning junk if it is not.
///
/// Returns by value, so bind it to a local before reaching for anything that
/// borrows from it. `mustParse(line).tags.value(k)` hands back a string_view
/// into a temporary that dies at the end of the statement — CHECK_EQ then
/// reads freed memory. Use tagValue() for that case.
inline mircale::Message mustParse(std::string_view line) {
    mircale::ParseResult result = mircale::parse(line);
    CHECK_EQ(result.error, mircale::ParseError::None);
    return result.message;
}

/// Parses `line` and copies one tag value out, so the result outlives the
/// message it came from.
inline std::string tagValue(std::string_view line, std::string_view key) {
    return std::string(mustParse(line).tags.value(key));
}
