// SPDX-License-Identifier: GPL-3.0-or-later

// Well-formed lines, mostly captured from real networks.

#include "support.h"

using miracle::parse;

TEST(ping_with_trailing_only) {
    const auto msg = mustParse("PING :LAG1467893222");
    CHECK(!msg.hasPrefix());
    CHECK_EQ(msg.command, "PING");
    CHECK_EQ(msg.params, Params{"LAG1467893222"});
}

TEST(privmsg_to_channel) {
    const auto msg = mustParse(":jonaz!~jonaz@host.example PRIVMSG #linux :hello world");
    CHECK_EQ(msg.prefix.nick, "jonaz");
    CHECK_EQ(msg.prefix.user, "~jonaz");
    CHECK_EQ(msg.prefix.host, "host.example");
    CHECK(!msg.prefix.isServer());
    CHECK_EQ(msg.command, "PRIVMSG");
    CHECK_EQ(msg.params, Params{"#linux", "hello world"});
}

TEST(welcome_numeric) {
    const auto msg = mustParse(
        ":tolkien.freenode.net 001 miracle "
        ":Welcome to the freenode Internet Relay Chat Network miracle");
    CHECK(msg.prefix.isServer());
    CHECK_EQ(msg.prefix.nick, "tolkien.freenode.net");
    CHECK(msg.isNumeric());
    CHECK_EQ(msg.numeric(), 1);
    CHECK_EQ(msg.param(0), "miracle");
}

TEST(names_reply_353) {
    const auto msg = mustParse(":irc.libera.chat 353 mynick = #linux :mynick @op +voiced regular");
    CHECK_EQ(msg.numeric(), 353);
    CHECK_EQ(msg.params, Params{"mynick", "=", "#linux", "mynick @op +voiced regular"});
}

TEST(isupport_005) {
    const auto msg = mustParse(
        ":irc.libera.chat 005 miracle CHANTYPES=# EXCEPTS INVEX "
        "CHANMODES=eIbq,k,flj,CFLMPQScgimnprstz PREFIX=(ov)@+ "
        ":are supported by this server");
    CHECK_EQ(msg.numeric(), 5);
    CHECK_EQ(msg.param(1), "CHANTYPES=#");
    CHECK_EQ(msg.param(4), "CHANMODES=eIbq,k,flj,CFLMPQScgimnprstz");
    CHECK_EQ(msg.param(5), "PREFIX=(ov)@+");
    CHECK_EQ(msg.param(6), "are supported by this server");
}

TEST(join_has_no_trailing) {
    const auto msg = mustParse(":jonaz!~jonaz@1.2.3.4 JOIN #miracle");
    CHECK_EQ(msg.command, "JOIN");
    CHECK_EQ(msg.params, Params{"#miracle"});
}

TEST(quit_with_reason) {
    const auto msg = mustParse(":jonaz!~jonaz@host QUIT :Ping timeout: 260 seconds");
    CHECK_EQ(msg.params, Params{"Ping timeout: 260 seconds"});
}

TEST(mode_with_repeated_params) {
    const auto msg = mustParse(":op!u@h MODE #chan +ooo alice bob carol");
    CHECK_EQ(msg.params, Params{"#chan", "+ooo", "alice", "bob", "carol"});
}

TEST(cap_ls) {
    const auto msg = mustParse(":irc.libera.chat CAP * LS :multi-prefix sasl account-notify");
    CHECK_EQ(msg.command, "CAP");
    CHECK_EQ(msg.params, Params{"*", "LS", "multi-prefix sasl account-notify"});
}

TEST(registration_lines_have_no_prefix) {
    const auto nick = mustParse("NICK miracle");
    CHECK(!nick.hasPrefix());
    CHECK_EQ(nick.params, Params{"miracle"});

    const auto user = mustParse("USER miracle 0 * :Miracle IRC");
    CHECK_EQ(user.params, Params{"miracle", "0", "*", "Miracle IRC"});
}

TEST(command_with_no_params) {
    const auto msg = mustParse(":jonaz!u@h QUIT");
    CHECK_EQ(msg.command, "QUIT");
    CHECK(msg.params.empty());
    CHECK_EQ(msg.param(0), "");
}

TEST(empty_trailing_parameter) {
    const auto msg = mustParse(":jonaz!u@h PRIVMSG #chan :");
    CHECK_EQ(msg.params, Params{"#chan", ""});
}

TEST(trailing_keeps_colons_and_spacing) {
    const auto msg = mustParse(":jonaz!u@h PRIVMSG #chan :hello :world: how  are   you");
    CHECK_EQ(msg.param(1), "hello :world: how  are   you");
}

TEST(runs_of_spaces_between_fields_are_tolerated) {
    const auto msg = mustParse("PRIVMSG   #chan    :hi there");
    CHECK_EQ(msg.params, Params{"#chan", "hi there"});
}

TEST(line_terminators_are_stripped) {
    const auto crlf = mustParse("PING :x\r\n");
    const auto lf = mustParse("PING :x\n");
    const auto cr = mustParse("PING :x\r");
    CHECK_EQ(crlf.params, Params{"x"});
    CHECK_EQ(lf.params, Params{"x"});
    CHECK_EQ(cr.params, Params{"x"});
}

TEST(command_is_upcased) {
    const auto lower = mustParse("privmsg #c :hi");
    const auto mixed = mustParse("PrIvMsG #c :hi");
    CHECK_EQ(lower.command, "PRIVMSG");
    CHECK_EQ(mixed.command, "PRIVMSG");
}

TEST(prefix_forms) {
    const auto server = mustParse(":irc.example.net PING");
    CHECK_EQ(server.prefix.nick, "irc.example.net");
    CHECK(server.prefix.user.empty());
    CHECK(server.prefix.host.empty());
    CHECK(server.prefix.isServer());

    const auto nickHost = mustParse(":jonaz@host.example PING");
    CHECK_EQ(nickHost.prefix.nick, "jonaz");
    CHECK(nickHost.prefix.user.empty());
    CHECK_EQ(nickHost.prefix.host, "host.example");

    const auto nickUser = mustParse(":jonaz!~jonaz PING");
    CHECK_EQ(nickUser.prefix.nick, "jonaz");
    CHECK_EQ(nickUser.prefix.user, "~jonaz");
    CHECK(nickUser.prefix.host.empty());
}

TEST(first_at_sign_after_the_bang_ends_the_user_part) {
    // Neither nicks nor idents may contain '@', so a second one belongs to the
    // host as far as we are concerned. Documented here because the opposite
    // rule — last '@' wins — is a plausible-looking wrong guess.
    const auto msg = mustParse(":jonaz!we@ird@real.host PING");
    CHECK_EQ(msg.prefix.nick, "jonaz");
    CHECK_EQ(msg.prefix.user, "we");
    CHECK_EQ(msg.prefix.host, "ird@real.host");
}

TEST(trailing_flag_records_the_colon) {
    CHECK(mustParse("PRIVMSG #c :hi").trailing);
    CHECK(mustParse("PRIVMSG #c :").trailing);
    CHECK(!mustParse("JOIN #c").trailing);
    CHECK(!mustParse(":op!u@h MODE #c +o alice").trailing);
    CHECK(!mustParse("QUIT").trailing);
}

TEST(ctcp_action_is_just_a_privmsg_payload) {
    const auto msg = mustParse(":jonaz!u@h PRIVMSG #chan :\001ACTION waves\001");
    CHECK_EQ(msg.param(1), "\001ACTION waves\001");
}

TEST(numeric_helpers) {
    CHECK_EQ(mustParse(":s 001 n :x").numeric(), 1);
    CHECK_EQ(mustParse(":s 353 n :x").numeric(), 353);
    CHECK_EQ(mustParse(":s 999 n :x").numeric(), 999);

    const auto notNumeric = mustParse("PING :x");
    CHECK(!notNumeric.isNumeric());
    CHECK_EQ(notNumeric.numeric(), -1);
}

TEST(fifteen_parameters) {
    const auto msg = mustParse("CMD a b c d e f g h i j k l m n :trailing text");
    CHECK_EQ(msg.params.size(), std::size_t{15});
    CHECK_EQ(msg.param(14), "trailing text");
}

TEST(ipv6_host_in_prefix) {
    const auto msg = mustParse(":jonaz!~j@2001:db8::1 PRIVMSG #c :hi");
    CHECK_EQ(msg.prefix.host, "2001:db8::1");
    CHECK_EQ(msg.param(1), "hi");
}
