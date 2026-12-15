// SPDX-License-Identifier: GPL-3.0-or-later

// The scripting engine: parsing, evaluation, conditions, events, timers, and
// above all that what somebody says can never become code.

#include "miracle/script.h"
#include "testing.h"

#include <string>
#include <vector>

using miracle::script::Context;
using miracle::script::Engine;

namespace {

struct FakeHost : miracle::script::Host {
    std::vector<std::string> commands;  ///< "name args"
    std::vector<std::string> echoes;    ///< "window|text"
    std::vector<std::string> errors;
    int saves = 0;
    std::vector<std::string> ops = {"alice"};

    bool command(std::string_view name, std::string_view args, const Context&) override {
        // The client's own commands; anything else is not the client's.
        if (name != "msg" && name != "me" && name != "notice" && name != "quit") {
            return false;
        }
        commands.push_back(std::string(name) + (args.empty() ? "" : " " + std::string(args)));
        return true;
    }
    void echo(std::string_view window, std::string_view text, const Context&) override {
        echoes.push_back(std::string(window) + "|" + std::string(text));
    }
    std::optional<std::string> identifier(std::string_view name, const std::vector<std::string>&,
                                          const Context&) override {
        if (name == "me") {
            return std::string("miracle");
        }
        return std::nullopt;
    }
    std::optional<bool> condition(std::string_view op, std::string_view left, std::string_view,
                                  const Context&) override {
        if (op == "isop") {
            for (const auto& o : ops) {
                if (o == left) {
                    return true;
                }
            }
            return false;
        }
        return std::nullopt;
    }
    void error(std::string_view text, const Context&) override { errors.emplace_back(text); }
    void globalsChanged() override { ++saves; }
};

Context channelContext(const std::string& nick, const std::string& text) {
    Context c;
    c.window = "#chan";
    c.chan = "#chan";
    c.nick = nick;
    c.address = "u@host";
    std::string word;
    for (char ch : text + " ") {
        if (ch == ' ') {
            if (!word.empty()) {
                c.args.push_back(word);
            }
            word.clear();
        } else {
            word += ch;
        }
    }
    return c;
}

std::string eval(Engine& engine, const std::string& text, const Context& c = {}) {
    return engine.evaluate(text, c);
}

}  // namespace

TEST(script_evaluates_identifiers_and_arguments) {
    FakeHost host;
    Engine engine(host);
    const Context c = channelContext("bob", "one two three");
    CHECK_EQ(eval(engine, "$nick said $1 and $2-", c), std::string("bob said one and two three"));
    CHECK_EQ(eval(engine, "$0 words, $3 last, $1-2 first", c), std::string("3 words, three last, one two first"));
    CHECK_EQ(eval(engine, "hi $me in $chan", c), std::string("hi miracle in #chan"));
    CHECK_EQ(eval(engine, "$nick $+ : hello", c), std::string("bob: hello"));
    CHECK_EQ(eval(engine, "$+(a,b,c)"), std::string("abc"));
    CHECK_EQ(eval(engine, "costs $ 5 and 100%"), std::string("costs $ 5 and 100%"));
    CHECK_EQ(eval(engine, "$fulladdress", c), std::string("bob!u@host"));
}

TEST(script_string_identifiers) {
    FakeHost host;
    Engine engine(host);
    CHECK_EQ(eval(engine, "$len(hello world)"), std::string("11"));
    CHECK_EQ(eval(engine, "$upper(abc) $lower(DeF)"), std::string("ABC def"));
    CHECK_EQ(eval(engine, "$left(abcdef,2) $right(abcdef,2) $left(abcdef,-2)"),
             std::string("ab ef abcd"));
    CHECK_EQ(eval(engine, "$mid(abcdef,2,3)"), std::string("bcd"));
    CHECK_EQ(eval(engine, "$replace(Hello World,o,0,l,1)"), std::string("He110 W0r1d"));
    CHECK_EQ(eval(engine, "$remove(banana,a)"), std::string("bnn"));
    CHECK_EQ(eval(engine, "$pos(banana,an,2) $count(banana,a)"), std::string("4 3"));
    CHECK_EQ(eval(engine, "$str(ab,3)"), std::string("ababab"));
    CHECK_EQ(eval(engine, "$chr(65) $+ $asc(A)"), std::string("A65"));
    // As in mIRC, an identifier starts a word: inside one it is text.
    CHECK_EQ(eval(engine, "a$me"), std::string("a$me"));
    CHECK_EQ(eval(engine, "$strip(\x02" "bold\x02 \x03" "4red)"), std::string("bold red"));
    CHECK_EQ(eval(engine, "$len($upper($left(hello,3)))"), std::string("3"));
}

TEST(script_token_identifiers) {
    FakeHost host;
    Engine engine(host);
    CHECK_EQ(eval(engine, "$gettok(a.b.c.d,2,46)"), std::string("b"));
    CHECK_EQ(eval(engine, "$gettok(a.b.c.d,-1,46)"), std::string("d"));
    CHECK_EQ(eval(engine, "$gettok(a.b.c.d,2-,46)"), std::string("b.c.d"));
    CHECK_EQ(eval(engine, "$gettok(a.b.c.d,0,46)"), std::string("4"));
    CHECK_EQ(eval(engine, "$numtok(a b  c,32)"), std::string("3"));
    CHECK_EQ(eval(engine, "$addtok(a.b,c,46) $addtok(a.b,B,46)"), std::string("a.b.c a.b"));
    CHECK_EQ(eval(engine, "$deltok(a.b.c,2,46)"), std::string("a.c"));
    CHECK_EQ(eval(engine, "$istok(a.b.c,B,46) $istokcs(a.b.c,B,46)"), std::string("$true $false"));
    CHECK_EQ(eval(engine, "$findtok(a.b.c.b,b,2,46)"), std::string("4"));
    CHECK_EQ(eval(engine, "$sorttok(c.a.b,46)"), std::string("a.b.c"));
    CHECK_EQ(eval(engine, "$sorttok(10 9 100,32,n)"), std::string("9 10 100"));
    CHECK_EQ(eval(engine, "$instok(a.c,b,2,46) $puttok(a.x.c,b,2,46)"), std::string("a.b.c a.b.c"));
    CHECK_EQ(eval(engine, "$remtok(a.b.a,a,0,46)"), std::string("b"));
}

TEST(script_calc) {
    CHECK_EQ(miracle::script::formatNumber(*miracle::script::calculate("1 + 2 * 3")), std::string("7"));
    CHECK_EQ(miracle::script::formatNumber(*miracle::script::calculate("(1 + 2) * 3")), std::string("9"));
    CHECK_EQ(miracle::script::formatNumber(*miracle::script::calculate("2 ^ 10")), std::string("1024"));
    CHECK_EQ(miracle::script::formatNumber(*miracle::script::calculate("7 / 2")), std::string("3.5"));
    CHECK_EQ(miracle::script::formatNumber(*miracle::script::calculate("7 % 3")), std::string("1"));
    CHECK_EQ(miracle::script::formatNumber(*miracle::script::calculate("-3 + 1")), std::string("-2"));
    CHECK_EQ(miracle::script::formatNumber(*miracle::script::calculate("1 / 0")), std::string("0"));
    CHECK_EQ(miracle::script::formatNumber(*miracle::script::calculate("1/3")), std::string("0.333333"));
    CHECK(!miracle::script::calculate("1 +").has_value());
    CHECK(!miracle::script::calculate("rm -rf").has_value());
    FakeHost host;
    Engine engine(host);
    CHECK_EQ(eval(engine, "$calc(2 + 2)"), std::string("4"));
    CHECK_EQ(eval(engine, "$int(3.9) $round(3.14159,2) $abs(-4)"), std::string("3 3.14 4"));
}

TEST(script_wildcards) {
    using miracle::script::wildcardMatch;
    CHECK(wildcardMatch("*hello*", "well HELLO there"));
    CHECK(wildcardMatch("h?llo", "hallo"));
    CHECK(!wildcardMatch("h?llo", "hllo"));
    CHECK(wildcardMatch("*", ""));
    CHECK(!wildcardMatch("!dice*", "roll !dice"));
}

TEST(script_aliases_and_commands) {
    FakeHost host;
    Engine engine(host);
    const auto result = engine.load("test.mrc",
                                    "alias hi msg $chan hello $1!\n"
                                    "alias greet {\n"
                                    "  hi $1\n"
                                    "  me waves | notice $1 welcome\n"
                                    "}\n");
    CHECK(result.ok);
    CHECK_EQ(result.aliases, std::size_t(2));
    CHECK(engine.hasAlias("GREET"));
    const Context c = channelContext("bob", "");
    CHECK(engine.runCommand("greet", "carol", c));
    CHECK_EQ(host.commands.size(), std::size_t(3));
    CHECK_EQ(host.commands[0], std::string("msg #chan hello carol!"));
    CHECK_EQ(host.commands[1], std::string("me waves"));
    CHECK_EQ(host.commands[2], std::string("notice carol welcome"));
    CHECK(!engine.runCommand("nothing", "", c));
}

TEST(script_return_values_as_identifiers) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("t", "alias double return $calc($1 * 2)\n"
                           "alias -l secret return hidden\n"
                           "alias useit return $secret\n")
              .ok);
    CHECK_EQ(eval(engine, "$double(21)"), std::string("42"));
    CHECK_EQ(eval(engine, "$double($double(2))"), std::string("8"));
    // A local alias is for its own script only.
    CHECK_EQ(eval(engine, "$secret"), std::string());
    CHECK_EQ(eval(engine, "$useit"), std::string("hidden"));
    CHECK(!engine.hasAlias("secret"));
}

TEST(script_variables) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("t", "alias v {\n"
                           "  var %a = 1, %b = $calc(%a + 1), %c $upper(x)\n"
                           "  echo -a %a %b %c\n"
                           "  set %count 5\n"
                           "  inc %count\n"
                           "  inc %count 10\n"
                           "  dec %a\n"
                           "  echo -a %a %count\n"
                           "}\n")
              .ok);
    engine.runCommand("v", "", {});
    CHECK_EQ(host.echoes.size(), std::size_t(2));
    CHECK_EQ(host.echoes[0], std::string("-a|1 2 X"));
    CHECK_EQ(host.echoes[1], std::string("-a|0 16"));
    CHECK_EQ(engine.globals().at("count"), std::string("16"));
    CHECK(engine.globals().count("a") == 0);  // a local stays local
    CHECK(host.saves > 0);
    engine.runCommand("unset", "%co*", {});
    CHECK(engine.globals().empty());
}

TEST(script_globals_round_trip) {
    std::map<std::string, std::string> g{{"greeting", "hello world"}, {"n", "3"}, {"bad", "a\nb"}};
    const auto text = Engine::formatGlobals(g);
    const auto back = Engine::parseGlobals(text);
    CHECK_EQ(back.at("greeting"), std::string("hello world"));
    CHECK_EQ(back.at("n"), std::string("3"));
    CHECK_EQ(back.at("bad"), std::string("a b"));
}

TEST(script_conditions) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("t",
                      "alias t {\n"
                      "  if ($1 == hello) echo -a eq\n"
                      "  if ($1 === HELLO) echo -a cs\n"
                      "  if ($len($1) > 3 && $1 != nope) { echo -a long }\n"
                      "  if (ell isin $1) echo -a isin\n"
                      "  if (h*o iswm $1) echo -a iswm\n"
                      "  if (!$2) echo -a no2\n"
                      "  if ((1 == 2) || (2 == 2)) echo -a group\n"
                      "  if (5 isnum 1-10) echo -a range\n"
                      "  if (x !isin $1) echo -a notin\n"
                      "  if (alice isop #chan) echo -a op\n"
                      "  if ($1 == x) echo -a never\n"
                      "  elseif ($1 == hello) echo -a elseif\n"
                      "  else echo -a never2\n"
                      "  if (0) { echo -a never3 } | else { echo -a else }\n"
                      "}\n")
              .ok);
    engine.runCommand("t", "hello", {});
    std::string got;
    for (const auto& e : host.echoes) {
        got += e.substr(3) + " ";
    }
    CHECK_EQ(got, std::string("eq long isin iswm no2 group range notin op elseif else "));
    CHECK(host.errors.empty());
}

TEST(script_iif_and_short_circuit) {
    FakeHost host;
    Engine engine(host);
    CHECK_EQ(eval(engine, "$iif(1 == 1,yes,no) $iif(a == b,yes,no)"), std::string("yes no"));
    // The side of && that does not count is not run: $sideeffect would echo.
    CHECK(engine.load("t", "alias sideeffect { echo -a ran | return 1 }\n").ok);
    CHECK(engine.execute("if (0 && $sideeffect) noop", {}));
    CHECK(engine.execute("if (1 || $sideeffect) noop", {}));
    CHECK(host.echoes.empty());
}

TEST(script_while_break_continue) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.execute("var %i = 0, %out\n"
                         "while (%i < 10) {\n"
                         "  inc %i\n"
                         "  if (%i == 3) continue\n"
                         "  if (%i > 5) break\n"
                         "  var %out = %out %i\n"
                         "}\n"
                         "echo -a %out",
                         {}));
    CHECK_EQ(host.echoes.size(), std::size_t(1));
    CHECK_EQ(host.echoes[0], std::string("-a| 1 2 4 5"));
}

TEST(script_runaway_loop_is_stopped) {
    FakeHost host;
    Engine engine(host);
    engine.setStepLimit(1000);
    CHECK(engine.execute("while (1) { noop }", {}));
    CHECK_EQ(host.errors.size(), std::size_t(1));
    CHECK(host.errors[0].find("loop") != std::string::npos);
    // And infinite recursion.
    CHECK(engine.load("t", "alias r r").ok);
    engine.runCommand("r", "", {});
    CHECK_EQ(host.errors.size(), std::size_t(2));
}

TEST(script_events_match_and_halt) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("bot.mrc",
                      "on *:TEXT:!hi*:#:{ msg $chan hi $nick }\n"
                      "on *:TEXT:*:?:msg $nick private\n"
                      "on *:TEXT:*:#other:msg #other other\n"
                      "on ^*:TEXT:*spam*:#:{ haltdef }\n"
                      "on *:JOIN:#:{ notice $nick welcome to $chan }\n")
              .ok);
    Context c = channelContext("bob", "!hi there");
    CHECK(!engine.fire("TEXT", c, "!hi there"));
    CHECK_EQ(host.commands.size(), std::size_t(1));
    CHECK_EQ(host.commands[0], std::string("msg #chan hi bob"));

    // Only the first match in a script: "*spam*" in the same file after !hi
    // does not run for "!hi spam", and so nothing is halted.
    host.commands.clear();
    CHECK(!engine.fire("TEXT", channelContext("bob", "!hi spam"), "!hi spam"));
    CHECK_EQ(host.commands.size(), std::size_t(1));

    // But on its own, haltdef halts.
    CHECK(engine.fire("TEXT", channelContext("bob", "buy spam"), "buy spam"));

    Context priv = channelContext("carol", "psst");
    priv.chan.clear();
    priv.window = "carol";
    host.commands.clear();
    engine.fire("TEXT", priv, "psst");
    CHECK_EQ(host.commands.size(), std::size_t(1));
    CHECK_EQ(host.commands[0], std::string("msg carol private"));

    host.commands.clear();
    engine.fire("JOIN", channelContext("dave", ""));
    CHECK_EQ(host.commands.size(), std::size_t(1));
    CHECK_EQ(host.commands[0], std::string("notice dave welcome to #chan"));
}

TEST(script_events_from_several_scripts_all_run) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("a", "on *:TEXT:*:#:msg $chan a").ok);
    CHECK(engine.load("b", "on *:TEXT:*:#:msg $chan b").ok);
    engine.fire("TEXT", channelContext("x", "y"), "y");
    CHECK_EQ(host.commands.size(), std::size_t(2));
    CHECK(engine.unload("a"));
    host.commands.clear();
    engine.fire("TEXT", channelContext("x", "y"), "y");
    CHECK_EQ(host.commands.size(), std::size_t(1));
    CHECK_EQ(host.commands[0], std::string("msg #chan b"));
}

TEST(script_regex_events) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("r", "on $*:TEXT:/^!roll (\\d+)$/i:#:msg $chan rolled $regml(1)").ok);
    engine.fire("TEXT", channelContext("bob", "!ROLL 20"), "!ROLL 20");
    CHECK_EQ(host.commands.size(), std::size_t(1));
    CHECK_EQ(host.commands[0], std::string("msg #chan rolled 20"));
    engine.fire("TEXT", channelContext("bob", "!roll x"), "!roll x");
    CHECK_EQ(host.commands.size(), std::size_t(1));
}

TEST(script_raw_events) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("r", "raw 433:*:{ echo -s nick taken: $2 | halt }").ok);
    Context c;
    c.extra["numeric"] = "433";
    c.args = {"me", "taken", "Nickname", "is", "already", "in", "use"};
    CHECK(engine.fire("RAW", c, "Nickname is already in use"));
    CHECK_EQ(host.echoes.size(), std::size_t(1));
    CHECK_EQ(host.echoes[0], std::string("-s|nick taken: taken"));
    c.extra["numeric"] = "432";
    CHECK(!engine.fire("RAW", c, "x"));
}

TEST(script_what_people_say_never_becomes_code) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("echo.mrc", "on *:TEXT:*:#:{ msg $chan you said: $1- }").ok);
    const std::string evil = "hi | quit bye } { dcc send me ~/.ssh/id_rsa $me %x $chr(124)";
    engine.fire("TEXT", channelContext("mallory", evil), evil);
    CHECK_EQ(host.commands.size(), std::size_t(1));
    // One command, msg, carrying exactly what was said, unevaluated.
    CHECK_EQ(host.commands[0], "msg #chan you said: " + evil);
}

TEST(script_typed_commands_are_literal_unless_double_slash) {
    FakeHost host;
    Engine engine(host);
    engine.runCommand("echo", "-a $me", {});
    engine.runCommand("echo", "-a $me", {}, /*evaluate=*/true);
    CHECK_EQ(host.echoes.size(), std::size_t(2));
    CHECK_EQ(host.echoes[0], std::string("-a|$me"));
    CHECK_EQ(host.echoes[1], std::string("-a|miracle"));
}

TEST(script_timers_run_their_code_later) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("t", "alias later { var %who = $1 | timerwave 2 1 msg $chan bye %who }").ok);
    engine.runCommand("later", "bob", channelContext("x", ""));
    CHECK(host.commands.empty());
    const auto due = engine.nextTimer();
    CHECK(due.has_value());
    engine.runTimers(*due);
    CHECK_EQ(host.commands.size(), std::size_t(1));
    CHECK_EQ(host.commands[0], std::string("msg #chan bye bob"));
    engine.runTimers(*engine.nextTimer());
    CHECK_EQ(host.commands.size(), std::size_t(2));
    CHECK(!engine.nextTimer().has_value());  // two times, then gone

    engine.runCommand("timer", "0 5 echo -a tick", {});
    CHECK(engine.nextTimer().has_value());
    engine.runCommand("timers", "off", {});
    CHECK(!engine.nextTimer().has_value());
}

TEST(script_syntax_errors_install_nothing) {
    FakeHost host;
    Engine engine(host);
    auto result = engine.load("bad.mrc", "alias ok echo -a ok\n"
                                         "alias broken {\n"
                                         "  if ($1 == x { echo -a\n");
    CHECK(!result.ok);
    CHECK(!result.errors.empty());
    CHECK(!engine.isLoaded("bad.mrc"));
    CHECK(!engine.hasAlias("ok"));

    result = engine.load("bad2.mrc", "on *:NOSUCH:*:{ echo }\n");
    CHECK(!result.ok);
    CHECK(result.errors[0].find("bad2.mrc:1:") == 0);

    // A menu is skipped with a warning; the rest still loads.
    result = engine.load("menu.mrc", "menu channel {\n  Hello:/msg # hi\n}\nalias x echo -a x\n");
    CHECK(result.ok);
    CHECK(engine.hasAlias("x"));
    CHECK_EQ(result.errors.size(), std::size_t(1));
}

TEST(script_comments_and_layout) {
    FakeHost host;
    Engine engine(host);
    const auto result = engine.load("c.mrc",
                                    "; a comment\n"
                                    "/*\n"
                                    "  a block comment with alias inside\n"
                                    "*/\n"
                                    "#group on\n"
                                    "alias a {\n"
                                    "  ; comment in a body\n"
                                    "  if($1 == 1){ echo -a curly }\n"
                                    "  else {\n"
                                    "    echo -a other\n"
                                    "  }\n"
                                    "}\n"
                                    "#group end\n");
    CHECK(result.ok);
    engine.runCommand("a", "2", {});
    CHECK_EQ(host.echoes.size(), std::size_t(1));
    CHECK_EQ(host.echoes[0], std::string("-a|other"));
}

TEST(script_unknown_command_reports_line) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("u.mrc", "alias u {\n  echo -a one\n  nosuch thing\n  echo -a never\n}\n").ok);
    engine.runCommand("u", "", {});
    CHECK_EQ(host.echoes.size(), std::size_t(1));
    CHECK_EQ(host.errors.size(), std::size_t(1));
    CHECK_EQ(host.errors[0], std::string("u.mrc:3: /nosuch: no such command"));
}

TEST(script_halt_in_alias_stops_the_event) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("h", "alias stop halt\non *:TEXT:*:#:{ stop | msg $chan not reached }").ok);
    CHECK(engine.fire("TEXT", channelContext("a", "b"), "b"));
    CHECK(host.commands.empty());
    CHECK(host.errors.empty());
}

TEST(script_required_argument_halts_quietly) {
    FakeHost host;
    Engine engine(host);
    CHECK(engine.load("r", "alias need msg $chan $$1").ok);
    engine.runCommand("need", "", channelContext("a", ""));
    CHECK(host.commands.empty());
    CHECK(host.errors.empty());
}
