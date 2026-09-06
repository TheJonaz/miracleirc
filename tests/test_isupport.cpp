// SPDX-License-Identifier: GPL-3.0-or-later

// ISUPPORT. Everything here is a per-network fact that cannot be hardcoded —
// getting PREFIX or CHANMODES wrong desynchronises mode handling silently.

#include "miracle/isupport.h"
#include "support.h"

using miracle::CaseMapping;
using miracle::ChanModes;
using miracle::ISupport;
using miracle::PrefixMap;

namespace {

ISupport fromLine(std::string_view line) {
    ISupport isupport;
    isupport.apply(mustParse(line));
    return isupport;
}

}  // namespace

TEST(defaults_are_usable_before_any_005_arrives) {
    // A client has to handle traffic during registration, so the object must
    // be correct with no server input at all.
    const ISupport isupport;
    CHECK_EQ(isupport.caseMapping(), CaseMapping::Rfc1459);
    CHECK_EQ(isupport.prefixes().modes, "ov");
    CHECK_EQ(isupport.prefixes().prefixes, "@+");
    CHECK_EQ(isupport.chanTypes(), "#&");
    CHECK(isupport.isChannel("#linux"));
    CHECK(!isupport.isChannel("jonaz"));
}

TEST(applies_a_real_libera_005) {
    const ISupport isupport = fromLine(
        ":irc.libera.chat 005 miracle CHANTYPES=# "
        "CHANMODES=eIbq,k,flj,CFLMPQScgimnprstz PREFIX=(ov)@+ NETWORK=Libera.Chat "
        "CASEMAPPING=rfc1459 NICKLEN=16 MODES=4 :are supported by this server");

    CHECK_EQ(isupport.networkName(), "Libera.Chat");
    CHECK_EQ(isupport.chanTypes(), "#");
    CHECK_EQ(isupport.caseMapping(), CaseMapping::Rfc1459);
    CHECK_EQ(isupport.number("NICKLEN", 9), 16);
    CHECK_EQ(isupport.number("MODES", 3), 4);
    CHECK(!isupport.isChannel("&oldstyle"));  // CHANTYPES narrowed to '#'
}

TEST(the_trailing_prose_is_not_read_as_a_token) {
    const ISupport isupport = fromLine(
        ":s 005 me NETWORK=Example :are supported by this server");
    CHECK_EQ(isupport.networkName(), "Example");
    CHECK(!isupport.has("are"));
}

TEST(valueless_tokens_are_recorded) {
    const ISupport isupport = fromLine(":s 005 me EXCEPTS INVEX SAFELIST :blah");
    CHECK(isupport.has("EXCEPTS"));
    CHECK(isupport.has("INVEX"));
    CHECK_EQ(isupport.raw("EXCEPTS"), "");
    CHECK(!isupport.has("WALLCHOPS"));
}

TEST(negated_tokens_restore_the_default) {
    ISupport isupport;
    isupport.applyToken("CHANTYPES=#");
    CHECK_EQ(isupport.chanTypes(), "#");
    isupport.applyToken("-CHANTYPES");
    CHECK_EQ(isupport.chanTypes(), "#&");
    CHECK(!isupport.has("CHANTYPES"));
}

TEST(later_005_lines_override_earlier_ones) {
    ISupport isupport;
    isupport.applyToken("NICKLEN=9");
    isupport.applyToken("NICKLEN=30");
    CHECK_EQ(isupport.number("NICKLEN", 0), 30);
}

TEST(escaped_values_are_decoded) {
    ISupport isupport;
    isupport.applyToken("NETWORK=Two\\x20Words");
    CHECK_EQ(isupport.networkName(), "Two Words");
}

TEST(number_falls_back_when_absent_or_not_numeric) {
    ISupport isupport;
    CHECK_EQ(isupport.number("NICKLEN", 9), 9);
    isupport.applyToken("NICKLEN=abc");
    CHECK_EQ(isupport.number("NICKLEN", 9), 9);
    isupport.applyToken("NICKLEN=12x");
    CHECK_EQ(isupport.number("NICKLEN", 9), 9);
}

// --- PREFIX ---------------------------------------------------------------

TEST(prefix_map_pairs_modes_with_display_characters) {
    PrefixMap prefixes;
    CHECK(prefixes.assign("(qaohv)~&@%+"));
    CHECK_EQ(prefixes.prefixForMode('o'), '@');
    CHECK_EQ(prefixes.prefixForMode('v'), '+');
    CHECK_EQ(prefixes.prefixForMode('q'), '~');
    CHECK_EQ(prefixes.modeForPrefix('%'), 'h');
    CHECK_EQ(prefixes.prefixForMode('z'), '\0');
    CHECK(prefixes.isMode('h'));
    CHECK(!prefixes.isMode('b'));
    CHECK(prefixes.isPrefix('&'));
}

TEST(prefix_rank_orders_by_privilege) {
    PrefixMap prefixes;
    CHECK(prefixes.assign("(qaohv)~&@%+"));
    CHECK(prefixes.rank('~') < prefixes.rank('@'));
    CHECK(prefixes.rank('@') < prefixes.rank('+'));
    // An unknown prefix must sort after every known one, never before.
    CHECK(prefixes.rank('+') < prefixes.rank('?'));
}

TEST(highest_picks_the_most_privileged_held_prefix) {
    PrefixMap prefixes;
    CHECK(prefixes.assign("(qaohv)~&@%+"));
    CHECK_EQ(prefixes.highest("@+"), '@');
    CHECK_EQ(prefixes.highest("+@"), '@');
    CHECK_EQ(prefixes.highest("+"), '+');
    CHECK_EQ(prefixes.highest(""), '\0');
}

TEST(malformed_prefix_leaves_the_map_untouched) {
    PrefixMap prefixes;
    CHECK(!prefixes.assign("ov)@+"));      // no opening paren
    CHECK(!prefixes.assign("(ov@+"));      // no closing paren
    CHECK(!prefixes.assign("(ovh)@+"));    // lengths differ
    CHECK_EQ(prefixes.modes, "ov");
    CHECK_EQ(prefixes.prefixes, "@+");
}

TEST(a_network_with_no_status_modes) {
    ISupport isupport;
    isupport.applyToken("PREFIX=");
    CHECK_EQ(isupport.prefixes().modes, "");
    CHECK_EQ(isupport.prefixes().highest(""), '\0');
}

// --- CHANMODES ------------------------------------------------------------

TEST(chanmodes_classifies_each_group) {
    ChanModes modes;
    CHECK(modes.assign("eIbq,k,flj,CFLMPQScgimnprstz"));
    CHECK_EQ(modes.kindOf('b'), ChanModes::Kind::List);
    CHECK_EQ(modes.kindOf('k'), ChanModes::Kind::Param);
    CHECK_EQ(modes.kindOf('l'), ChanModes::Kind::ParamOnSet);
    CHECK_EQ(modes.kindOf('m'), ChanModes::Kind::Flag);
    CHECK_EQ(modes.kindOf('Z'), ChanModes::Kind::Unknown);
}

TEST(takes_param_depends_on_direction_for_type_c) {
    ChanModes modes;
    CHECK(modes.assign("eIbq,k,flj,CFLMPQScgimnprstz"));

    CHECK(modes.takesParam('b', true));
    CHECK(modes.takesParam('b', false));   // list modes take one either way
    CHECK(modes.takesParam('k', true));
    CHECK(modes.takesParam('k', false));
    CHECK(modes.takesParam('l', true));    // +l 50
    CHECK(!modes.takesParam('l', false));  // -l takes none
    CHECK(!modes.takesParam('m', true));

    // An unannounced mode must be assumed to take no parameter — guessing the
    // other way would eat the argument belonging to the next mode.
    CHECK(!modes.takesParam('Z', true));
}

TEST(malformed_chanmodes_leaves_the_defaults) {
    ChanModes modes;
    CHECK(!modes.assign("b,k"));  // fewer than four groups
    CHECK_EQ(modes.list, "b");
    CHECK_EQ(modes.flag, "imnpst");
}

TEST(chanmodes_tolerates_empty_groups) {
    ChanModes modes;
    CHECK(modes.assign("b,,,imnpst"));
    CHECK_EQ(modes.kindOf('b'), ChanModes::Kind::List);
    CHECK_EQ(modes.kindOf('m'), ChanModes::Kind::Flag);
    CHECK_EQ(modes.kindOf('k'), ChanModes::Kind::Unknown);
}
