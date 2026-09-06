// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>

#include "miracle/message.h"

namespace miracle {

/// Why a line could not be parsed.
///
/// Malformed input is reported, never thrown and never silently dropped: a
/// client that hides protocol errors is a client nobody can debug. The caller
/// decides whether to log, ignore, or disconnect.
enum class ParseError {
    None,
    EmptyLine,        ///< Nothing but whitespace or line terminators.
    MissingCommand,   ///< Tags and/or a prefix, then the line ran out.
    EmptyPrefix,      ///< A bare ':' where a prefix should be.
    InvalidCommand,   ///< Not all-alphabetic and not a three-digit numeric.
};

/// Human-readable name for an error, for logs and test failure output.
[[nodiscard]] std::string_view describe(ParseError error) noexcept;

struct ParseResult {
    ParseError error = ParseError::None;
    Message message;

    [[nodiscard]] bool ok() const noexcept { return error == ParseError::None; }
    explicit operator bool() const noexcept { return ok(); }
};

/// Parses one protocol line.
///
/// The line may carry a trailing CRLF or not. Runs of spaces between fields
/// are tolerated: the RFC specifies exactly one, but real networks and real
/// clients emit more, and rejecting those lines loses messages for no gain.
[[nodiscard]] ParseResult parse(std::string_view line);

/// Renders a message back to its wire form, without the trailing CRLF.
///
/// Round-trips any message that parse() produced. It is not byte-identical in
/// two harmless cases: `@foo=` normalises to `@foo`, and runs of spaces
/// between fields collapse to one.
///
/// Only the last parameter may contain spaces, be empty, or begin with ':'.
/// A message violating that cannot be represented on the wire; serialize()
/// still emits it, and it will be misread by the peer. Construct parameters
/// through the session layer rather than by hand and the situation does not
/// arise.
[[nodiscard]] std::string serialize(const Message& message);

}  // namespace miracle
