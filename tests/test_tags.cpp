// SPDX-License-Identifier: GPL-3.0-or-later

// IRCv3 message tags, including the escaping rules that are easy to get wrong.

#include "support.h"

TEST(server_time_and_msgid) {
    const auto msg = mustParse(
        "@time=2026-08-19T18:00:00.000Z;msgid=abc123 "
        ":jonaz!u@h PRIVMSG #chan :hi");
    CHECK_EQ(msg.tags.size(), std::size_t{2});
    CHECK_EQ(msg.tags.value("time"), "2026-08-19T18:00:00.000Z");
    CHECK_EQ(msg.tags.value("msgid"), "abc123");
    CHECK_EQ(msg.command, "PRIVMSG");
}

TEST(valueless_tag_differs_from_absent_tag) {
    const auto msg = mustParse("@solo PING :x");
    CHECK(msg.tags.has("solo"));
    CHECK_EQ(msg.tags.value("solo"), "");
    CHECK(!msg.tags.has("absent"));
    CHECK(msg.tags.find("absent") == nullptr);
}

TEST(empty_value_after_equals_reads_as_valueless) {
    const auto msg = mustParse("@key= PING :x");
    CHECK(msg.tags.has("key"));
    CHECK_EQ(msg.tags.value("key"), "");
}

TEST(escape_semicolon) {
    CHECK_EQ(tagValue("@k=a\\:b PING :x", "k"), "a;b");
}

TEST(escape_space) {
    CHECK_EQ(tagValue("@k=a\\sb PING :x", "k"), "a b");
}

TEST(escape_backslash) {
    CHECK_EQ(tagValue("@k=a\\\\b PING :x", "k"), "a\\b");
}

TEST(escape_cr_and_lf) {
    CHECK_EQ(tagValue("@k=a\\rb PING :x", "k"), "a\rb");
    CHECK_EQ(tagValue("@k=a\\nb PING :x", "k"), "a\nb");
}

TEST(undefined_escape_drops_the_backslash) {
    // The spec says an unrecognised sequence keeps the character and loses
    // the backslash, rather than being an error.
    CHECK_EQ(tagValue("@k=a\\qb PING :x", "k"), "aqb");
}

TEST(lone_trailing_backslash_is_dropped) {
    CHECK_EQ(tagValue("@k=ab\\ PING :x", "k"), "ab");
}

TEST(client_only_and_vendor_prefixed_keys) {
    const auto msg = mustParse("@+draft/reply=42;example.com/foo=bar PRIVMSG #c :x");
    CHECK_EQ(msg.tags.value("+draft/reply"), "42");
    CHECK_EQ(msg.tags.value("example.com/foo"), "bar");
}

TEST(empty_items_are_skipped) {
    const auto doubled = mustParse("@a;;b PING :x");
    CHECK_EQ(doubled.tags.size(), std::size_t{2});

    const auto trailingSemi = mustParse("@a; PING :x");
    CHECK_EQ(trailingSemi.tags.size(), std::size_t{1});
    CHECK(trailingSemi.tags.has("a"));
}

TEST(insertion_order_is_preserved) {
    const auto msg = mustParse("@z=1;a=2;m=3 PING :x");
    const auto& entries = msg.tags.entries();
    CHECK_EQ(entries.size(), std::size_t{3});
    CHECK_EQ(entries[0].first, "z");
    CHECK_EQ(entries[1].first, "a");
    CHECK_EQ(entries[2].first, "m");
}

TEST(duplicate_key_overwrites_in_place) {
    const auto msg = mustParse("@a=1;b=2;a=3 PING :x");
    CHECK_EQ(msg.tags.size(), std::size_t{2});
    CHECK_EQ(msg.tags.value("a"), "3");
    CHECK_EQ(msg.tags.entries()[0].first, "a");
}

TEST(tags_without_a_prefix) {
    const auto msg = mustParse("@batch=1 PRIVMSG #c :hi");
    CHECK(!msg.hasPrefix());
    CHECK_EQ(msg.tags.value("batch"), "1");
    CHECK_EQ(msg.command, "PRIVMSG");
}

TEST(escaped_space_survives_field_splitting) {
    // The escaped space must not be mistaken for the separator that ends the
    // tag field — this is the classic tag parsing bug.
    const auto msg = mustParse("@k=one\\stwo PRIVMSG #c :hi");
    CHECK_EQ(msg.tags.value("k"), "one two");
    CHECK_EQ(msg.command, "PRIVMSG");
    CHECK_EQ(msg.params, Params{"#c", "hi"});
}
