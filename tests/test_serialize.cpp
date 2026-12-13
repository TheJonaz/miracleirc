// SPDX-License-Identifier: GPL-3.0-or-later

// serialize(), and the round-trip property that keeps parse() and serialize()
// honest about each other.

#include "support.h"

using miracle::Message;
using miracle::parse;
using miracle::serialize;

namespace {

/// Parses then re-serialises, which must reproduce the input byte for byte
/// for any line already in canonical form.
void expectRoundTrip(std::string_view line) {
    const miracle::ParseResult result = parse(line);
    CHECK_EQ(result.error, miracle::ParseError::None);
    CHECK_EQ(serialize(result.message), std::string(line));
}

}  // namespace

TEST(round_trips_canonical_lines) {
    expectRoundTrip("PING :LAG1467893222");
    expectRoundTrip("NICK miracle");
    expectRoundTrip("USER miracle 0 * :Miracle IRC");
    expectRoundTrip(":jonaz!~jonaz@host.example PRIVMSG #linux :hello world");
    expectRoundTrip(":jonaz!~jonaz@host.example JOIN #miracle");
    expectRoundTrip(":irc.libera.chat 353 mynick = #linux :mynick @op +voiced");
    expectRoundTrip(":op!u@h MODE #chan +ooo alice bob carol");
    expectRoundTrip(":irc.libera.chat CAP * LS :multi-prefix sasl");
    expectRoundTrip("@time=2026-08-19T18:00:00.000Z :jonaz!u@h PRIVMSG #c :hi");
    expectRoundTrip("@a=1;b=2 PING :x");
    expectRoundTrip("@valueless PING :x");
    expectRoundTrip(":jonaz!u@h QUIT");
}

TEST(colon_is_added_only_where_it_is_needed) {
    // trailing defaults to false, so a hand-built message gets a colon only
    // where the parameter could not otherwise be read back.
    Message msg;
    msg.command = "PRIVMSG";
    msg.params = {"#chan", "plain"};
    CHECK_EQ(serialize(msg), "PRIVMSG #chan plain");

    msg.params = {"#chan", "two words"};
    CHECK_EQ(serialize(msg), "PRIVMSG #chan :two words");

    msg.params = {"#chan", ""};
    CHECK_EQ(serialize(msg), "PRIVMSG #chan :");

    msg.params = {"#chan", ":starts with colon"};
    CHECK_EQ(serialize(msg), "PRIVMSG #chan ::starts with colon");
}

TEST(serialises_a_prefix) {
    Message msg;
    msg.prefix = {"jonaz", "~jonaz", "host.example"};
    msg.command = "PRIVMSG";
    msg.params = {"#c", "hi"};
    msg.trailing = true;
    CHECK_EQ(serialize(msg), ":jonaz!~jonaz@host.example PRIVMSG #c :hi");

    msg.prefix = {"irc.example.net", "", ""};
    CHECK_EQ(serialize(msg), ":irc.example.net PRIVMSG #c :hi");

    msg.prefix = {"jonaz", "", "host.example"};
    CHECK_EQ(serialize(msg), ":jonaz@host.example PRIVMSG #c :hi");
}

TEST(escapes_tag_values_on_the_way_out) {
    Message msg;
    msg.command = "PING";
    msg.tags.set("k", "a;b");
    CHECK_EQ(serialize(msg), "@k=a\\:b PING");

    msg.tags.clear();
    msg.tags.set("k", "a b");
    CHECK_EQ(serialize(msg), "@k=a\\sb PING");

    msg.tags.clear();
    msg.tags.set("k", "a\\b");
    CHECK_EQ(serialize(msg), "@k=a\\\\b PING");

    msg.tags.clear();
    msg.tags.set("k", "a\r\nb");
    CHECK_EQ(serialize(msg), "@k=a\\r\\nb PING");
}

TEST(tag_escaping_survives_a_full_round_trip) {
    const std::string original = "@k=semi\\:space\\sslash\\\\end PRIVMSG #c :hi";
    const miracle::ParseResult first = parse(original);
    CHECK_EQ(first.error, miracle::ParseError::None);
    CHECK_EQ(first.message.tags.value("k"), "semi;space slash\\end");
    CHECK_EQ(serialize(first.message), original);
}

TEST(normalisations_that_are_not_byte_identical) {
    // An empty tag value collapses to the valueless form, and runs of spaces
    // between fields collapse to one. Both are semantically identical and
    // documented on serialize().
    CHECK_EQ(serialize(mustParse("@foo= PING :x")), "@foo PING :x");
    CHECK_EQ(serialize(mustParse("PRIVMSG   #c    :hi")), "PRIVMSG #c :hi");
}

TEST(round_trip_is_stable_after_the_first_pass) {
    // Even where the first pass normalises, a second pass must change nothing
    // further — otherwise the two functions disagree about canonical form.
    for (const std::string_view line : {
             "@foo= PING :x",
             "PRIVMSG   #c    :hi",
             ":a!b@c   PRIVMSG   #d   :e f",
             "@a;;b PING :x",
         }) {
        const std::string once = serialize(mustParse(line));
        const std::string twice = serialize(mustParse(once));
        CHECK_EQ(twice, once);
    }
}

TEST(line_endings_cannot_be_serialized_into_a_message) {
    // CR, LF and NUL would end the line where the parameter meant to go on,
    // and the remainder would be read by the server as another command.
    miracle::Message message;
    message.command = "PRIVMSG";
    message.params = {"#c\r\nQUIT", std::string("hi\r\nQUIT :bye\0x", 15)};
    message.trailing = true;
    CHECK_EQ(serialize(message), "PRIVMSG #cQUIT :hiQUIT :byex");

    miracle::Message tagged;
    tagged.tags.set("k\ney", "v");
    tagged.prefix.nick = "a\rb";
    tagged.command = "PING";
    CHECK_EQ(serialize(tagged), "@key=v :ab PING");
}
