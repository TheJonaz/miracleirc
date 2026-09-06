// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Glue between the generic harness in testing.h and libmiracle's own types,
// so that CHECK_EQ can print a ParseError or a Prefix when a case fails.

#include <string>
#include <vector>

#include "miracle/casemap.h"
#include "miracle/isupport.h"
#include "miracle/linkify.h"
#include "miracle/parser.h"
#include "testing.h"

namespace testing {

inline std::string display(miracle::ParseError error) {
    return std::string(miracle::describe(error));
}

inline std::string display(miracle::CaseMapping mapping) {
    return std::string(miracle::caseMappingName(mapping));
}

inline std::string display(miracle::ChanModes::Kind kind) {
    switch (kind) {
        case miracle::ChanModes::Kind::List: return "List";
        case miracle::ChanModes::Kind::Param: return "Param";
        case miracle::ChanModes::Kind::ParamOnSet: return "ParamOnSet";
        case miracle::ChanModes::Kind::Flag: return "Flag";
        case miracle::ChanModes::Kind::Unknown: return "Unknown";
    }
    return "?";
}

inline std::string display(miracle::LinkKind kind) {
    switch (kind) {
        case miracle::LinkKind::Url: return "Url";
        case miracle::LinkKind::Channel: return "Channel";
        case miracle::LinkKind::Email: return "Email";
        case miracle::LinkKind::Nick: return "Nick";
    }
    return "?";
}

inline std::string display(const miracle::Prefix& prefix) {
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
inline miracle::Message mustParse(std::string_view line) {
    miracle::ParseResult result = miracle::parse(line);
    CHECK_EQ(result.error, miracle::ParseError::None);
    return result.message;
}

/// Parses `line` and copies one tag value out, so the result outlives the
/// message it came from.
inline std::string tagValue(std::string_view line, std::string_view key) {
    return std::string(mustParse(line).tags.value(key));
}
