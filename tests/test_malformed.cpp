// SPDX-License-Identifier: GPL-3.0-or-later

// Broken input. Every case must report a specific error rather than crash,
// throw, or quietly produce a message that looks plausible.

#include "support.h"

using mircale::parse;
using mircale::ParseError;

namespace {

void expectError(std::string_view line, ParseError expected) {
    const mircale::ParseResult result = parse(line);
    CHECK_EQ(result.error, expected);
    CHECK(!result.ok());
    CHECK(!static_cast<bool>(result));
}

}  // namespace

TEST(empty_input) {
    expectError("", ParseError::EmptyLine);
    expectError("   ", ParseError::EmptyLine);
    expectError("\r\n", ParseError::EmptyLine);
    expectError("  \r\n", ParseError::EmptyLine);
}

TEST(tags_but_nothing_after_them) {
    expectError("@time=123", ParseError::MissingCommand);
    expectError("@time=123 ", ParseError::MissingCommand);
    expectError("@time=123    ", ParseError::MissingCommand);
}

TEST(prefix_but_nothing_after_it) {
    expectError(":irc.example.net", ParseError::MissingCommand);
    expectError(":irc.example.net ", ParseError::MissingCommand);
    expectError("@a=1 :irc.example.net  ", ParseError::MissingCommand);
}

TEST(bare_colon_is_an_empty_prefix) {
    expectError(":", ParseError::EmptyPrefix);
    expectError(": PING", ParseError::EmptyPrefix);
    expectError(":  PING :x", ParseError::EmptyPrefix);
}

TEST(commands_must_be_alphabetic_or_three_digits) {
    expectError("PR1VMSG #c :x", ParseError::InvalidCommand);
    expectError("12 x", ParseError::InvalidCommand);
    expectError("1234 x", ParseError::InvalidCommand);
    expectError("1 x", ParseError::InvalidCommand);
    expectError("PRIVMSG! #c :x", ParseError::InvalidCommand);
    expectError("-- #c :x", ParseError::InvalidCommand);
}

TEST(a_lone_trailing_marker_is_not_a_command) {
    expectError(":x", ParseError::MissingCommand);
    expectError(":nick!u@h :not a command", ParseError::InvalidCommand);
}

TEST(errors_leave_the_message_untouched) {
    const mircale::ParseResult result = parse("PR1VMSG #c :x");
    CHECK_EQ(result.error, ParseError::InvalidCommand);
    CHECK(result.message.command.empty());
    CHECK(result.message.params.empty());
}

TEST(nul_and_control_bytes_do_not_break_the_scan) {
    // Servers should never send an embedded NUL, so the only requirement is
    // that the parser stays well-defined and carries the bytes through rather
    // than truncating at the NUL the way a C string would.
    const mircale::ParseResult result = parse(std::string_view("PRIVMSG #c :a\0b", 15));
    CHECK(result.ok());
    CHECK_EQ(result.message.command, "PRIVMSG");
    CHECK_EQ(result.message.param(1).size(), std::size_t{3});
}

TEST(very_long_line_is_handled) {
    std::string line = "PRIVMSG #c :";
    line.append(8192, 'x');
    const mircale::ParseResult result = parse(line);
    CHECK(result.ok());
    CHECK_EQ(result.message.param(1).size(), std::size_t{8192});
}

TEST(describe_covers_every_error) {
    CHECK_EQ(mircale::describe(ParseError::None), "none");
    CHECK_EQ(mircale::describe(ParseError::EmptyLine), "empty line");
    CHECK_EQ(mircale::describe(ParseError::MissingCommand), "missing command");
    CHECK_EQ(mircale::describe(ParseError::EmptyPrefix), "empty prefix");
    CHECK_EQ(mircale::describe(ParseError::InvalidCommand), "invalid command");
}
