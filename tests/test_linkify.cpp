// SPDX-License-Identifier: GPL-3.0-or-later

// Link detection over a rendered line. The cases that matter here are the
// boundaries: where a link stops, what the surrounding prose gets to keep, and
// which of two readings of the same bytes wins. Getting those wrong is not a
// crash, it is a client that quietly opens the wrong thing when clicked.

#include "miracle/linkify.h"
#include "support.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

using miracle::detectLinks;
using miracle::Link;
using miracle::LinkKind;

namespace {

using Texts = std::vector<std::string>;

std::vector<Link> linksIn(std::string_view text, std::string_view chanTypes = "#&") {
    return detectLinks(text, chanTypes);
}

/// The matched spans as text.
///
/// Most cases are really asserting begin and length together, and reading them
/// back out of the input proves both at once without spelling out offsets that
/// tell a later reader nothing.
Texts matches(std::string_view text, std::string_view chanTypes = "#&") {
    Texts out;
    for (const Link& link : detectLinks(text, chanTypes)) {
        out.emplace_back(text.substr(link.begin, link.length));
    }
    return out;
}

/// The kind of one link, by value.
///
/// CHECK_EQ binds a reference to what it is given, so `linksIn(line)[0].kind`
/// would leave that reference pointing into a vector that died at the end of
/// the statement. Returning a copy sidesteps it.
LinkKind kindAt(std::string_view text, std::size_t index,
                std::string_view chanTypes = "#&") {
    return detectLinks(text, chanTypes).at(index).kind;
}

Texts targets(std::string_view text, std::string_view chanTypes = "#&") {
    Texts out;
    for (const Link& link : detectLinks(text, chanTypes)) {
        out.push_back(link.target);
    }
    return out;
}

}  // namespace

TEST(empty_input_yields_nothing) {
    CHECK_EQ(matches(""), Texts{});
    CHECK(detectLinks("").empty());
}

TEST(prose_without_links_yields_nothing) {
    CHECK_EQ(matches("hello there, how are you? fine: thanks!"), Texts{});
}

TEST(plain_http_url) {
    const std::string_view line = "go to http://example.com now";
    CHECK_EQ(matches(line), Texts{"http://example.com"});
    CHECK_EQ(targets(line), Texts{"http://example.com"});
    CHECK_EQ(kindAt(line, 0), LinkKind::Url);
}

TEST(https_url_with_a_path_query_and_fragment) {
    // The '#' inside the URL must not also surface as a channel: the URL
    // starts earlier, so it swallows the rest of the token.
    const std::string_view line = "https://example.com/a/b?q=1&r=2#frag";
    CHECK_EQ(matches(line), Texts{"https://example.com/a/b?q=1&r=2#frag"});
    CHECK_EQ(linksIn(line).size(), std::size_t{1});
}

TEST(scheme_matching_ignores_case_but_the_target_is_verbatim) {
    // Servers and users capitalise however they like; the click has to go to
    // exactly what was written, since the path may be case-sensitive.
    CHECK_EQ(matches("HTTPS://Example.COM/Path"), Texts{"HTTPS://Example.COM/Path"});
    CHECK_EQ(targets("HTTPS://Example.COM/Path"), Texts{"HTTPS://Example.COM/Path"});
}

TEST(the_other_recognised_schemes) {
    const std::string_view line =
        "ftp://files.example.com irc://irc.libera.chat/#linux "
        "ircs://irc.example.net gopher://gopher.example.org/1";
    CHECK_EQ(matches(line), Texts{"ftp://files.example.com",
                                  "irc://irc.libera.chat/#linux",
                                  "ircs://irc.example.net",
                                  "gopher://gopher.example.org/1"});
}

TEST(an_unrecognised_scheme_is_left_alone) {
    // javascript: and friends must never become one click away from a user.
    CHECK_EQ(matches("javascript://example.com/x"), Texts{});
    CHECK_EQ(matches("file:///etc/passwd"), Texts{});
}

TEST(mailto_url_is_one_url_and_not_also_an_email) {
    const std::string_view line = "write to mailto:me@example.com please";
    CHECK_EQ(matches(line), Texts{"mailto:me@example.com"});
    const auto found = linksIn(line);
    CHECK_EQ(found.size(), std::size_t{1});
    CHECK_EQ(found[0].kind, LinkKind::Url);
    CHECK_EQ(found[0].target, "mailto:me@example.com");
}

TEST(a_scheme_with_nothing_behind_it_is_not_a_link) {
    CHECK_EQ(matches("https:// is a prefix"), Texts{});
    CHECK_EQ(matches("http://"), Texts{});
    CHECK_EQ(matches("mailto:"), Texts{});
}

TEST(a_url_ends_at_whitespace) {
    CHECK_EQ(matches("https://example.com/a\tb"), Texts{"https://example.com/a"});
}

TEST(a_url_ends_at_a_control_byte) {
    // A stray formatting byte the stripper missed is a delimiter, never part
    // of the address.
    CHECK_EQ(matches("https://example.com/a\x03 more"), Texts{"https://example.com/a"});
    CHECK_EQ(matches("https://example.com/a\x07 more"), Texts{"https://example.com/a"});
}

TEST(a_glued_prefix_does_not_start_a_url) {
    // The "http://" here is the tail of a longer word, not a scheme.
    CHECK_EQ(matches("xhttp://example.com"), Texts{});
}

TEST(every_listed_trailing_punctuation_is_excluded) {
    CHECK_EQ(matches("see https://example.com/foo. ok"), Texts{"https://example.com/foo"});
    for (const char punctuation : std::string(".,;:!?'\"")) {
        const std::string line = "https://example.com/foo" + std::string(1, punctuation);
        CHECK_EQ(matches(line), Texts{"https://example.com/foo"});
    }
}

TEST(a_run_of_trailing_punctuation_is_excluded) {
    CHECK_EQ(matches("really?! https://example.com/foo?!"),
             Texts{"https://example.com/foo"});
    CHECK_EQ(matches("https://example.com/foo).,"), Texts{"https://example.com/foo"});
}

TEST(punctuation_inside_the_url_is_kept) {
    // Only the tail is suspect: a full stop or comma mid-path is addressing.
    CHECK_EQ(matches("https://example.com/a.b,c/d!e"),
             Texts{"https://example.com/a.b,c/d!e"});
}

TEST(parens_are_kept_only_while_they_balance) {
    // A paren the URL opened itself belongs to the URL — Wikipedia builds its
    // article titles that way and truncating one gives a 404.
    CHECK_EQ(matches("https://en.wikipedia.org/wiki/Foo_(bar)"),
             Texts{"https://en.wikipedia.org/wiki/Foo_(bar)"});
    CHECK_EQ(matches("(see https://example.com/foo)"), Texts{"https://example.com/foo"});
    // The classic: the URL opens and closes its own paren, the sentence opens
    // one in front of it. Only the sentence's closer may be dropped.
    CHECK_EQ(matches("(https://example.com/a_(b))"), Texts{"https://example.com/a_(b)"});
}

TEST(square_and_curly_brackets_balance_the_same_way) {
    CHECK_EQ(matches("[https://example.com/foo]"), Texts{"https://example.com/foo"});
    CHECK_EQ(matches("{https://example.com/foo}"), Texts{"https://example.com/foo"});
    CHECK_EQ(matches("https://example.com/a[b]"), Texts{"https://example.com/a[b]"});
}

TEST(angle_brackets_fence_a_url_off) {
    // <...> is the conventional way to protect a URL from the punctuation
    // around it, so the brackets themselves are never part of the match.
    CHECK_EQ(matches("<https://example.com>"), Texts{"https://example.com"});
    CHECK_EQ(matches("<https://example.com/foo.>."), Texts{"https://example.com/foo"});
}

TEST(a_bare_www_host_is_normalised_to_https) {
    // Nobody scheme-qualified it, so guessing plaintext http would be a
    // downgrade on every single link.
    CHECK_EQ(matches("try www.example.com today"), Texts{"www.example.com"});
    CHECK_EQ(targets("try www.example.com today"), Texts{"https://www.example.com"});
}

TEST(a_bare_www_host_keeps_its_path_and_loses_its_full_stop) {
    CHECK_EQ(matches("www.example.com/a/b."), Texts{"www.example.com/a/b"});
    CHECK_EQ(targets("www.example.com/a/b."), Texts{"https://www.example.com/a/b"});
}

TEST(www_with_nothing_after_the_dot_is_not_a_link) {
    // "the site is at www." names no host, and linking it would hand the user
    // a click that can only fail.
    CHECK_EQ(matches("the site is at www."), Texts{});
    CHECK_EQ(matches("www."), Texts{});
    CHECK_EQ(matches("www. see below"), Texts{});
    CHECK_EQ(matches("www.-example.com"), Texts{});
}

TEST(www_inside_a_longer_host_is_not_a_link) {
    // "sub.www.example.com" is one host with no scheme and no www prefix of
    // its own; matching from the inner "www." would link a fragment of it.
    CHECK_EQ(matches("sub.www.example.com"), Texts{});
}

TEST(a_bare_email_address) {
    const std::string_view line = "mail jonaz@example.com about it";
    CHECK_EQ(matches(line), Texts{"jonaz@example.com"});
    CHECK_EQ(targets(line), Texts{"mailto:jonaz@example.com"});
    CHECK_EQ(kindAt(line, 0), LinkKind::Email);
}

TEST(the_full_local_part_character_set) {
    CHECK_EQ(matches("first.last+tag_1%x-y@mail.example.co.uk"),
             Texts{"first.last+tag_1%x-y@mail.example.co.uk"});
}

TEST(an_email_at_the_end_of_a_sentence) {
    // The full stop scans as a domain character, so it has to be shed before
    // the TLD is judged or the address would fail its own validation.
    CHECK_EQ(matches("write to me@example.com."), Texts{"me@example.com"});
    CHECK_EQ(matches("<me@example.com>"), Texts{"me@example.com"});
    CHECK_EQ(matches("(me@example.com)"), Texts{"me@example.com"});
}

TEST(an_address_without_a_dotted_domain_is_not_an_email) {
    CHECK_EQ(matches("root@localhost"), Texts{});
    CHECK_EQ(matches("me@.com"), Texts{});
}

TEST(a_tld_must_be_two_or_more_letters) {
    CHECK_EQ(matches("me@example.c"), Texts{});
    CHECK_EQ(matches("me@example.c1"), Texts{});
    CHECK_EQ(matches("me@example.io"), Texts{"me@example.io"});
}

TEST(an_email_inside_a_url_is_not_reported_twice) {
    const std::string_view line = "http://user@example.com/private";
    const auto found = linksIn(line);
    CHECK_EQ(found.size(), std::size_t{1});
    CHECK_EQ(found[0].kind, LinkKind::Url);
    CHECK_EQ(found[0].target, "http://user@example.com/private");
}

TEST(an_email_wins_a_tie_against_a_bare_host) {
    // Both readings cover exactly the same bytes; the one with an '@' in the
    // middle is what the sender meant.
    const auto found = linksIn("www.a@b.com");
    CHECK_EQ(found.size(), std::size_t{1});
    CHECK_EQ(found[0].kind, LinkKind::Email);
    CHECK_EQ(found[0].target, "mailto:www.a@b.com");
}

TEST(a_plain_channel) {
    const std::string_view line = "join #linux now";
    CHECK_EQ(matches(line), Texts{"#linux"});
    CHECK_EQ(targets(line), Texts{"#linux"});
    CHECK_EQ(kindAt(line, 0), LinkKind::Channel);
    // The default covers local channels too.
    CHECK_EQ(matches("try &local too"), Texts{"&local"});
}

TEST(chantypes_narrowed_to_hash_drops_ampersand_channels) {
    // A network that only serves '#' should not light up something the user
    // cannot join.
    CHECK_EQ(matches("try &local too", "#"), Texts{});
    CHECK_EQ(matches("try #linux too", "#"), Texts{"#linux"});
}

TEST(chantypes_can_be_widened) {
    // '!' safe channels exist on a few networks and arrive via ISUPPORT.
    CHECK_EQ(matches("join !ABCDEchan", "#&!"), Texts{"!ABCDEchan"});
    CHECK_EQ(matches("join !ABCDEchan"), Texts{});
}

TEST(a_bare_prefix_character_is_not_a_channel) {
    CHECK_EQ(matches("see issue # 5"), Texts{});
    CHECK_EQ(matches("#"), Texts{});
}

TEST(a_run_of_symbols_is_not_a_channel) {
    // ASCII art and dividers, not channels.
    CHECK_EQ(matches("....#####....."), Texts{});
    CHECK_EQ(matches("#!#!#! ---"), Texts{});
    // A letter or a digit anywhere is enough.
    CHECK_EQ(matches("join #c++"), Texts{"#c++"});
    CHECK_EQ(matches("#1"), Texts{"#1"});
}

TEST(a_prefix_glued_to_the_back_of_a_word_is_not_a_channel) {
    // "C#" is a language and "abc#def" is one token; neither is a channel.
    CHECK_EQ(matches("I write C# daily"), Texts{});
    CHECK_EQ(matches("abc#def"), Texts{});
    CHECK_EQ(matches("issue7#3"), Texts{});
}

TEST(punctuation_in_front_of_a_channel_is_allowed) {
    CHECK_EQ(matches("we said: #linux"), Texts{"#linux"});
    CHECK_EQ(matches("(#linux"), Texts{"#linux"});
    // And the flip side of the rule below: a name runs to its delimiters, so
    // a closing paren behind one is kept rather than guessed away.
    CHECK_EQ(matches("(#linux)"), Texts{"#linux)"});
}

TEST(a_channel_keeps_its_trailing_punctuation) {
    // Unlike a URL, a channel name legitimately contains '.', '!' and '-',
    // and there is no scheme anchoring the guess — so "#foo." is treated as
    // the name it may well be rather than trimmed on a hunch.
    CHECK_EQ(matches("come to #foo."), Texts{"#foo."});
    CHECK_EQ(matches("#foo-bar.baz"), Texts{"#foo-bar.baz"});
}

TEST(a_channel_ends_at_a_comma) {
    // JOIN echoes arrive as comma-separated lists, and each name in one has to
    // be clickable on its own.
    CHECK_EQ(matches("#a,#b"), Texts{"#a", "#b"});
}

TEST(a_channel_ends_at_a_control_byte) {
    // BEL is the one byte RFC 2812 explicitly bans from a channel name.
    CHECK_EQ(matches("#chan\x07 tail"), Texts{"#chan"});
}

TEST(a_url_followed_immediately_by_a_channel) {
    const std::string_view line = "https://x.com #chan";
    const auto found = linksIn(line);
    CHECK_EQ(matches(line), Texts{"https://x.com", "#chan"});
    CHECK_EQ(found[0].kind, LinkKind::Url);
    CHECK_EQ(found[1].kind, LinkKind::Channel);
}

TEST(several_links_in_one_line) {
    const std::string_view line =
        "ping jonaz@example.com about https://example.com/bug in #linux, thanks";
    CHECK_EQ(matches(line),
             Texts{"jonaz@example.com", "https://example.com/bug", "#linux"});
    CHECK_EQ(targets(line), Texts{"mailto:jonaz@example.com",
                                  "https://example.com/bug", "#linux"});
}

TEST(offsets_are_byte_offsets_not_character_counts) {
    // "héllo " is seven bytes but six characters. The renderer indexes the
    // same buffer we were handed, so bytes are the only offsets that line up.
    const std::string_view line = "héllo https://example.com";
    const auto found = linksIn(line);
    CHECK_EQ(found.size(), std::size_t{1});
    CHECK_EQ(found[0].begin, std::size_t{7});
    CHECK_EQ(found[0].length, std::size_t{19});
    CHECK_EQ(line.substr(found[0].begin, found[0].length), "https://example.com");
}

TEST(multi_byte_text_inside_and_after_a_link) {
    // An internationalised host has to survive intact, and the link after it
    // still has to be found at the right byte.
    const std::string_view line = "見て https://例え.jp/道 と #linux";
    CHECK_EQ(matches(line), Texts{"https://例え.jp/道", "#linux"});
    const auto found = linksIn(line);
    CHECK_EQ(line.substr(found[1].begin, found[1].length), "#linux");
}

TEST(a_link_directly_after_a_multi_byte_character_still_matches) {
    // CJK text often runs a URL straight up against a character with no
    // space, so a non-ASCII byte in front must not block the match.
    CHECK_EQ(matches("見てhttps://example.com"), Texts{"https://example.com"});
}

TEST(results_are_sorted_and_never_overlap) {
    const std::string_view line =
        "a@b.com http://x.com/(y) #c &d <https://z.example/q?e=1> f@g.example.net.";
    const auto found = linksIn(line);
    CHECK_EQ(found.size(), std::size_t{6});
    for (std::size_t i = 1; i < found.size(); ++i) {
        CHECK(found[i - 1].begin < found[i].begin);
        CHECK(found[i - 1].begin + found[i - 1].length <= found[i].begin);
    }
}

TEST(nicks_are_never_reported) {
    // Deciding a word is a nick needs the member list, which lives in the
    // session layer; this function must not guess.
    for (const Link& link : linksIn("jonaz: hi, see #linux and me@example.com")) {
        CHECK(link.kind != LinkKind::Nick);
    }
    CHECK_EQ(matches("jonaz: hi there"), Texts{});
}
