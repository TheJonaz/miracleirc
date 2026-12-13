// SPDX-License-Identifier: GPL-3.0-or-later

// The protocol state machine, driven entirely by feeding it strings and
// reading back what it published. No socket is involved anywhere in this
// file — that property is the whole point of keeping libmiracle pure.

#include "miracle/session.h"
#include "support.h"

#include <optional>

using miracle::Channel;
using miracle::EventBus;
using miracle::Session;
using miracle::SessionConfig;

namespace {

/// A session wired to a bus, recording every event and every outbound line.
struct Harness {
    EventBus bus;
    Session session;
    std::vector<miracle::Event> events;
    std::vector<std::string> sent;

    explicit Harness(SessionConfig config = defaultConfig()) : session(bus, std::move(config)) {
        bus.observe([this](const miracle::Event& event) { events.push_back(event); });
        // Stands in for the transport, at the same priority the real one uses.
        bus.observe(
            [this](const miracle::Event& event) {
                if (const auto* out = std::get_if<miracle::ev::RawOut>(&event)) {
                    sent.push_back(serialize(out->message));
                }
            },
            EventBus::kTransportPriority);
    }

    static SessionConfig defaultConfig() {
        SessionConfig config;
        config.nick = "miracle";
        config.user = "miracle";
        config.realName = "MiracleIRC";
        return config;
    }

    void feed(std::string_view line) { session.onLine(line); }

    /// Runs registration so a test can start from a connected session.
    void registerNow(std::string_view nick = "miracle") {
        session.onConnected();
        feed(std::string(":irc.example.net 001 ") + std::string(nick) + " :Welcome");
        feed(":irc.example.net 005 " + std::string(nick) +
             " CHANTYPES=# PREFIX=(ov)@+ CHANMODES=eIbq,k,flj,CFLMPQScgimnprstz "
             "NETWORK=Example :are supported by this server");
        sent.clear();
        events.clear();
    }

    template <typename T>
    [[nodiscard]] const T* firstOf() const {
        for (const miracle::Event& event : events) {
            if (const T* found = std::get_if<T>(&event)) {
                return found;
            }
        }
        return nullptr;
    }

    template <typename T>
    [[nodiscard]] std::size_t countOf() const {
        std::size_t total = 0;
        for (const miracle::Event& event : events) {
            if (std::holds_alternative<T>(event)) {
                ++total;
            }
        }
        return total;
    }

    [[nodiscard]] const Channel* channel(std::string_view name) const {
        return session.network().channel(name);
    }
};

/// The member nicks of a channel, in display order.
std::vector<std::string> nicksOf(const Channel& channel) {
    std::vector<std::string> out;
    for (const miracle::User& user : channel.users()) {
        out.push_back(user.prefixes + user.nick);
    }
    return out;
}

}  // namespace

// --- registration ---------------------------------------------------------

TEST(registration_opens_with_cap_ls_then_nick_and_user) {
    Harness h;
    h.session.onConnected();
    // CAP LS leads. A server that speaks it suspends registration here; one
    // that does not ignores the line and registers on the NICK and USER.
    CHECK_EQ(h.sent, Params{"CAP LS 302", "NICK miracle", "USER miracle 0 * :MiracleIRC"});
    CHECK(!h.session.registered());
}

TEST(a_server_password_precedes_the_identity_commands) {
    SessionConfig config = Harness::defaultConfig();
    config.password = "hunter2";
    Harness h{config};
    h.session.onConnected();
    CHECK_EQ(h.sent, Params{"CAP LS 302", "PASS hunter2", "NICK miracle",
                            "USER miracle 0 * :MiracleIRC"});
}

// --- capability negotiation ------------------------------------------------

TEST(cap_ls_requests_only_what_is_both_offered_and_wanted) {
    Harness h;
    h.session.onConnected();
    h.sent.clear();
    // sasl and echo-message are offered but not asked for: nothing in this
    // client acts on them yet.
    h.feed(":irc.example.net CAP * LS :multi-prefix sasl=PLAIN echo-message cap-notify");
    CHECK_EQ(h.sent, Params{"CAP REQ :multi-prefix cap-notify"});
}

TEST(a_multiline_cap_ls_is_answered_only_once_it_ends) {
    Harness h;
    h.session.onConnected();
    h.sent.clear();
    // The '*' marks a continuation; requesting before the last line would ask
    // for a subset of what is on offer.
    h.feed(":irc.example.net CAP * LS * :multi-prefix sasl");
    CHECK(h.sent.empty());
    h.feed(":irc.example.net CAP * LS :userhost-in-names");
    CHECK_EQ(h.sent, Params{"CAP REQ :multi-prefix userhost-in-names"});
}

TEST(an_ack_records_the_capabilities_and_ends_negotiation) {
    Harness h;
    h.session.onConnected();
    h.feed(":irc.example.net CAP * LS :multi-prefix userhost-in-names");
    h.sent.clear();
    h.feed(":irc.example.net CAP * ACK :multi-prefix userhost-in-names");
    CHECK_EQ(h.sent, Params{"CAP END"});
    CHECK_EQ(h.session.capabilities(),
             std::vector<std::string>{"multi-prefix", "userhost-in-names"});
}

TEST(a_nak_still_ends_negotiation) {
    Harness h;
    h.session.onConnected();
    h.feed(":irc.example.net CAP * LS :multi-prefix");
    h.sent.clear();
    // Registration stays suspended until CAP END, so a refusal must not be
    // allowed to strand the connection.
    h.feed(":irc.example.net CAP * NAK :multi-prefix");
    CHECK_EQ(h.sent, Params{"CAP END"});
    CHECK(h.session.capabilities().empty());
}

TEST(a_server_offering_nothing_we_want_ends_negotiation_immediately) {
    Harness h;
    h.session.onConnected();
    h.sent.clear();
    h.feed(":irc.example.net CAP * LS :sasl echo-message");
    CHECK_EQ(h.sent, Params{"CAP END"});
}

TEST(a_server_that_ignores_cap_never_gets_a_stray_cap_end) {
    Harness h;
    h.session.onConnected();
    h.sent.clear();
    // No CAP reply ever arrives; the server just registers us.
    h.feed(":irc.example.net 001 miracle :Welcome");
    CHECK(h.session.registered());
    // A CAP NEW afterwards must not re-end a negotiation that is long over.
    h.feed(":irc.example.net CAP * NEW :multi-prefix");
    CHECK_EQ(h.sent, Params{"CAP REQ :multi-prefix"});
    h.feed(":irc.example.net CAP * ACK :multi-prefix");
    CHECK_EQ(h.sent, Params{"CAP REQ :multi-prefix"});
}

TEST(cap_del_withdraws_a_capability) {
    Harness h;
    h.session.onConnected();
    h.feed(":irc.example.net CAP * LS :multi-prefix cap-notify");
    h.feed(":irc.example.net CAP * ACK :multi-prefix cap-notify");
    h.feed(":irc.example.net CAP * DEL :multi-prefix");
    CHECK_EQ(h.session.capabilities(), std::vector<std::string>{"cap-notify"});
}

TEST(welcome_marks_us_registered_and_confirms_the_nick) {
    Harness h;
    h.session.onConnected();
    h.events.clear();
    // The server may hand back a different nick than we asked for, and its
    // answer is the authoritative one.
    h.feed(":irc.example.net 001 miracle2 :Welcome to Example");

    CHECK(h.session.registered());
    CHECK_EQ(h.session.network().myNick(), "miracle2");
    const auto* registered = h.firstOf<miracle::ev::Registered>();
    CHECK(registered != nullptr);
    if (registered != nullptr) {
        CHECK_EQ(registered->nick, "miracle2");
    }
}

TEST(a_taken_nick_is_retried_during_registration) {
    SessionConfig config = Harness::defaultConfig();
    config.alternativeNicks = {"miracle2", "miracle3"};
    Harness h{config};
    h.session.onConnected();
    h.sent.clear();

    h.feed(":irc.example.net 433 * miracle :Nickname is already in use");
    CHECK_EQ(h.sent, Params{"NICK miracle2"});

    h.sent.clear();
    h.feed(":irc.example.net 433 * miracle2 :Nickname is already in use");
    CHECK_EQ(h.sent, Params{"NICK miracle3"});

    // Alternatives exhausted: fall back to appending an underscore rather
    // than giving up on the connection.
    h.sent.clear();
    h.feed(":irc.example.net 433 * miracle3 :Nickname is already in use");
    CHECK_EQ(h.sent, Params{"NICK miracle3_"});
}

TEST(a_taken_nick_after_registration_is_not_retried) {
    // Once registered, 433 means a /nick failed. Retrying would rename the
    // user behind their back.
    Harness h;
    h.registerNow();
    h.feed(":irc.example.net 433 miracle taken :Nickname is already in use");
    CHECK(h.sent.empty());
}

TEST(ping_is_answered_automatically) {
    Harness h;
    h.registerNow();
    h.feed("PING :LAG12345");
    CHECK_EQ(h.sent, Params{"PONG :LAG12345"});
}

TEST(isupport_is_applied_from_005) {
    Harness h;
    h.registerNow();
    CHECK_EQ(h.session.network().isupport().networkName(), "Example");
    CHECK_EQ(h.session.network().name(), "Example");
    CHECK(h.session.network().isChannel("#linux"));
    CHECK(!h.session.network().isChannel("&old"));
}

// --- channel membership ---------------------------------------------------

TEST(joining_creates_the_channel_and_flags_it_as_ours) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");

    const auto* joined = h.firstOf<miracle::ev::Joined>();
    CHECK(joined != nullptr);
    if (joined != nullptr) {
        CHECK(joined->self);
        CHECK_EQ(joined->channel, "#linux");
    }
    CHECK(h.channel("#linux") != nullptr);
}

TEST(someone_else_joining_is_added_to_the_member_list) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.events.clear();
    h.feed(":alice!~a@host JOIN #linux");

    const auto* joined = h.firstOf<miracle::ev::Joined>();
    CHECK(joined != nullptr);
    if (joined != nullptr) {
        CHECK(!joined->self);
    }
    const Channel* channel = h.channel("#linux");
    CHECK(channel != nullptr);
    if (channel != nullptr) {
        CHECK(channel->hasUser("alice", h.session.network().caseMapping()));
    }
}

TEST(names_replies_populate_the_channel_with_status_prefixes) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":irc.example.net 353 miracle = #linux :@alice +bob carol");
    h.feed(":irc.example.net 353 miracle = #linux :dave");
    h.events.clear();
    h.feed(":irc.example.net 366 miracle #linux :End of /NAMES list.");

    CHECK_EQ(h.countOf<miracle::ev::NamesComplete>(), std::size_t{1});
    const Channel* channel = h.channel("#linux");
    CHECK(channel != nullptr);
    if (channel != nullptr) {
        // Sorted by status, then by folded nick.
        CHECK_EQ(nicksOf(*channel), Params{"@alice", "+bob", "carol", "dave"});
    }
}

TEST(multi_prefix_keeps_every_rank_a_user_holds) {
    // Without the capability a server reports only the strongest prefix. With
    // it, "@+alice" must keep both rather than collapsing to the first.
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":irc.example.net 353 miracle = #linux :@+alice +bob");
    h.feed(":irc.example.net 366 miracle #linux :End of /NAMES list.");

    const Channel* channel = h.channel("#linux");
    CHECK(channel != nullptr);
    if (channel != nullptr) {
        CHECK_EQ(nicksOf(*channel), Params{"@+alice", "+bob"});
    }
}

TEST(userhost_in_names_fills_in_the_user_and_host) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":irc.example.net 353 miracle = #linux :@alice!~ali@example.net bob");
    h.feed(":irc.example.net 366 miracle #linux :End of /NAMES list.");

    const Channel* channel = h.channel("#linux");
    CHECK(channel != nullptr);
    if (channel == nullptr) {
        return;
    }
    // The nick must not swallow the userhost, and the parts must land in the
    // fields a bare NAMES would leave empty.
    CHECK_EQ(nicksOf(*channel), Params{"@alice", "bob"});
    const miracle::User* alice = channel->findUser("alice", h.session.network().caseMapping());
    CHECK(alice != nullptr);
    if (alice != nullptr) {
        CHECK_EQ(alice->user, std::string{"~ali"});
        CHECK_EQ(alice->host, std::string{"example.net"});
    }
    // Without the capability there is nothing to split, and the fields stay
    // empty rather than being filled with guesses.
    const miracle::User* bob = channel->findUser("bob", h.session.network().caseMapping());
    CHECK(bob != nullptr);
    if (bob != nullptr) {
        CHECK(bob->user.empty());
        CHECK(bob->host.empty());
    }
}

TEST(a_repeated_names_burst_replaces_rather_than_merges) {
    // Otherwise a re-issued /names leaves members behind who have since left.
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":irc.example.net 353 miracle = #linux :alice bob carol");
    h.feed(":irc.example.net 366 miracle #linux :End");

    h.feed(":irc.example.net 353 miracle = #linux :alice");
    h.feed(":irc.example.net 366 miracle #linux :End");

    const Channel* channel = h.channel("#linux");
    CHECK(channel != nullptr);
    if (channel != nullptr) {
        CHECK_EQ(nicksOf(*channel), Params{"alice"});
    }
}

TEST(parting_ourselves_drops_the_channel) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":miracle!~m@host PART #linux :bye");

    const auto* parted = h.firstOf<miracle::ev::Parted>();
    CHECK(parted != nullptr);
    if (parted != nullptr) {
        CHECK(parted->self);
        CHECK_EQ(parted->reason, "bye");
    }
    CHECK(h.channel("#linux") == nullptr);
}

TEST(someone_else_parting_leaves_the_channel_in_place) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":alice!~a@host JOIN #linux");
    h.feed(":alice!~a@host PART #linux");

    const Channel* channel = h.channel("#linux");
    CHECK(channel != nullptr);
    if (channel != nullptr) {
        CHECK(!channel->hasUser("alice", h.session.network().caseMapping()));
        CHECK(channel->hasUser("miracle", h.session.network().caseMapping()));
    }
}

TEST(being_kicked_drops_the_channel) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":op!~o@host KICK #linux miracle :spam");

    const auto* kicked = h.firstOf<miracle::ev::Kicked>();
    CHECK(kicked != nullptr);
    if (kicked != nullptr) {
        CHECK(kicked->self);
        CHECK_EQ(kicked->who, "miracle");
        CHECK_EQ(kicked->reason, "spam");
    }
    CHECK(h.channel("#linux") == nullptr);
}

TEST(quit_removes_the_user_from_every_shared_channel) {
    // QUIT names no channel of its own, so the session has to work out which
    // windows are affected.
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":miracle!~m@host JOIN #qt");
    h.feed(":alice!~a@host JOIN #linux");
    h.feed(":alice!~a@host JOIN #qt");
    h.events.clear();

    h.feed(":alice!~a@host QUIT :Ping timeout: 260 seconds");

    const auto* quit = h.firstOf<miracle::ev::Quit>();
    CHECK(quit != nullptr);
    if (quit != nullptr) {
        CHECK_EQ(quit->reason, "Ping timeout: 260 seconds");
        CHECK_EQ(quit->channels, Params{"#linux", "#qt"});
    }
    CHECK(!h.channel("#linux")->hasUser("alice", h.session.network().caseMapping()));
    CHECK(!h.channel("#qt")->hasUser("alice", h.session.network().caseMapping()));
}

TEST(a_nick_change_is_applied_across_channels) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":alice!~a@host JOIN #linux");
    h.events.clear();

    h.feed(":alice!~a@host NICK alicia");

    const auto* changed = h.firstOf<miracle::ev::NickChanged>();
    CHECK(changed != nullptr);
    if (changed != nullptr) {
        CHECK(!changed->self);
        CHECK_EQ(changed->from, "alice");
        CHECK_EQ(changed->to, "alicia");
    }
    const auto mapping = h.session.network().caseMapping();
    CHECK(h.channel("#linux")->hasUser("alicia", mapping));
    CHECK(!h.channel("#linux")->hasUser("alice", mapping));
}

TEST(a_newcomer_is_sorted_into_the_member_list) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":irc.example.net 353 miracle = #linux :@zed +yan miracle walt");
    h.feed(":irc.example.net 366 miracle #linux :End of /NAMES list.");

    h.feed(":bob!~b@host JOIN #linux");
    h.feed(":Anna!~a@host JOIN #linux");

    // Plain members in folded order beneath the ranks, not appended last.
    CHECK_EQ(nicksOf(*h.channel("#linux")), Params{"@zed", "+yan", "Anna", "bob", "miracle", "walt"});
}

TEST(a_nick_change_resorts_the_member_list) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":irc.example.net 353 miracle = #linux :@zed adam miracle");
    h.feed(":irc.example.net 366 miracle #linux :End of /NAMES list.");

    h.feed(":adam!~a@host NICK zack");

    CHECK_EQ(nicksOf(*h.channel("#linux")), Params{"@zed", "miracle", "zack"});
}

TEST(our_own_nick_change_updates_the_session) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host NICK jonaz");

    CHECK_EQ(h.session.network().myNick(), "jonaz");
    const auto* changed = h.firstOf<miracle::ev::NickChanged>();
    CHECK(changed != nullptr);
    if (changed != nullptr) {
        CHECK(changed->self);
    }
}

TEST(bracket_nicks_are_matched_case_insensitively) {
    // The payoff from CaseMapping: these are one user on an rfc1459 network.
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":Nick[Away]!~n@host JOIN #linux");

    const auto mapping = h.session.network().caseMapping();
    CHECK(h.channel("#linux")->hasUser("nick{away}", mapping));
}

// --- modes ----------------------------------------------------------------

TEST(op_and_voice_move_prefixes_onto_users) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    // A real server always lists us in NAMES, and the burst replaces the
    // member list wholesale, so the fixture has to include us too.
    h.feed(":irc.example.net 353 miracle = #linux :alice bob carol miracle");
    h.feed(":irc.example.net 366 miracle #linux :End");

    h.feed(":op!~o@host MODE #linux +ov alice bob");
    CHECK_EQ(nicksOf(*h.channel("#linux")), Params{"@alice", "+bob", "carol", "miracle"});

    h.feed(":op!~o@host MODE #linux -o alice");
    CHECK_EQ(nicksOf(*h.channel("#linux")), Params{"+bob", "alice", "carol", "miracle"});
}

TEST(parameterless_modes_do_not_consume_arguments) {
    // The bug this guards: if +m were assumed to take a parameter, "alice"
    // would be eaten and +o would be applied to the wrong nick or to nobody.
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":irc.example.net 353 miracle = #linux :alice bob");
    h.feed(":irc.example.net 366 miracle #linux :End");

    h.feed(":op!~o@host MODE #linux +mo alice");
    CHECK(h.channel("#linux")->findUser("alice", h.session.network().caseMapping())
              ->hasPrefix('@'));
}

TEST(type_c_modes_consume_an_argument_only_when_set) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":irc.example.net 353 miracle = #linux :alice");
    h.feed(":irc.example.net 366 miracle #linux :End");

    // +l takes "50"; -l takes nothing; +o must therefore still find "alice".
    h.feed(":op!~o@host MODE #linux +l-l+o 50 alice");
    CHECK(h.channel("#linux")->findUser("alice", h.session.network().caseMapping())
              ->hasPrefix('@'));
}

TEST(a_truncated_mode_line_does_not_misassign_status) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":irc.example.net 353 miracle = #linux :alice bob");
    h.feed(":irc.example.net 366 miracle #linux :End");

    // Two status modes, one argument. The second must be dropped, not applied
    // to whatever happens to be next.
    h.feed(":op!~o@host MODE #linux +oo alice");
    const auto mapping = h.session.network().caseMapping();
    CHECK(h.channel("#linux")->findUser("alice", mapping)->hasPrefix('@'));
    CHECK(!h.channel("#linux")->findUser("bob", mapping)->hasPrefix('@'));
}

TEST(mode_changes_are_published_with_their_arguments) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.events.clear();
    h.feed(":op!~o@host MODE #linux +ov alice bob");

    const auto* modes = h.firstOf<miracle::ev::ModesChanged>();
    CHECK(modes != nullptr);
    if (modes != nullptr) {
        CHECK_EQ(modes->target, "#linux");
        CHECK_EQ(modes->modes, "+ov");
        CHECK_EQ(modes->args, Params{"alice", "bob"});
    }
}

// --- messages -------------------------------------------------------------

TEST(channel_and_private_messages_are_told_apart) {
    Harness h;
    h.registerNow();
    h.feed(":alice!~a@host PRIVMSG #linux :hello everyone");
    h.feed(":alice!~a@host PRIVMSG miracle :hello you");

    const auto* channelMsg = h.firstOf<miracle::ev::ChannelMessage>();
    CHECK(channelMsg != nullptr);
    if (channelMsg != nullptr) {
        CHECK_EQ(channelMsg->channel, "#linux");
        CHECK_EQ(channelMsg->text, "hello everyone");
        CHECK(!channelMsg->action);
    }

    const auto* privateMsg = h.firstOf<miracle::ev::PrivateMessage>();
    CHECK(privateMsg != nullptr);
    if (privateMsg != nullptr) {
        CHECK_EQ(privateMsg->text, "hello you");
    }
}

TEST(ctcp_action_is_unwrapped) {
    Harness h;
    h.registerNow();
    h.feed(":alice!~a@host PRIVMSG #linux :\001ACTION waves\001");

    const auto* message = h.firstOf<miracle::ev::ChannelMessage>();
    CHECK(message != nullptr);
    if (message != nullptr) {
        CHECK(message->action);
        CHECK_EQ(message->text, "waves");
    }
}

TEST(ctcp_version_is_a_request_and_is_answered) {
    Harness h;
    h.registerNow();
    h.sent.clear();
    h.feed(":alice!~a@host PRIVMSG miracle :\001VERSION\001");

    // It is a CTCP request, not a private message.
    const auto* request = h.firstOf<miracle::ev::CtcpRequest>();
    CHECK(request != nullptr);
    if (request != nullptr) {
        CHECK_EQ(request->command, "VERSION");
    }
    CHECK_EQ(h.countOf<miracle::ev::PrivateMessage>(), std::size_t{0});

    // And it is answered with a NOTICE back to the sender.
    CHECK_EQ(h.sent, Params{std::string("NOTICE alice :\001VERSION MiracleIRC\001")});
}

TEST(ctcp_ping_echoes_the_token) {
    Harness h;
    h.registerNow();
    h.sent.clear();
    h.feed(":alice!~a@host PRIVMSG miracle :\001PING 1234567890\001");
    CHECK_EQ(h.sent, Params{std::string("NOTICE alice :\001PING 1234567890\001")});
}

TEST(ctcp_replies_are_rationed) {
    // A burst of requests must not become a burst of replies: that is how a
    // stranger gets a client dropped for flooding. Every request is still
    // seen; only the answers stop.
    Harness h;
    h.registerNow();
    h.sent.clear();
    for (int i = 0; i < 50; ++i) {
        h.feed(":alice!~a@host PRIVMSG miracle :\001VERSION\001");
    }
    CHECK_EQ(h.countOf<miracle::ev::CtcpRequest>(), std::size_t{50});
    CHECK(h.sent.size() >= 1);
    CHECK(h.sent.size() <= 5);
}

TEST(ctcp_ping_cannot_smuggle_a_second_command) {
    // A bare CR inside the echoed token would end the line early on servers
    // that take CR as a terminator, and the rest would run as our command.
    Harness h;
    h.registerNow();
    h.sent.clear();
    h.feed(":alice!~a@host PRIVMSG miracle :\001PING 1\rQUIT :gone\001");
    CHECK_EQ(h.sent.size(), std::size_t{1});
    if (!h.sent.empty()) {
        CHECK(h.sent.front().find('\r') == std::string::npos);
        CHECK(h.sent.front().find('\n') == std::string::npos);
    }
}

TEST(ctcp_reply_is_its_own_event) {
    Harness h;
    h.registerNow();
    h.feed(":bob!~b@host NOTICE miracle :\001VERSION SomeClient 1.0\001");

    const auto* reply = h.firstOf<miracle::ev::CtcpReply>();
    CHECK(reply != nullptr);
    if (reply != nullptr) {
        CHECK_EQ(reply->command, "VERSION");
        CHECK_EQ(reply->args, "SomeClient 1.0");
    }
    CHECK_EQ(h.countOf<miracle::ev::NoticeMessage>(), std::size_t{0});
}

TEST(notices_are_their_own_event) {
    Harness h;
    h.registerNow();
    h.feed(":irc.example.net NOTICE miracle :*** Checking ident");

    const auto* notice = h.firstOf<miracle::ev::NoticeMessage>();
    CHECK(notice != nullptr);
    if (notice != nullptr) {
        CHECK_EQ(notice->text, "*** Checking ident");
    }
    CHECK_EQ(h.countOf<miracle::ev::PrivateMessage>(), std::size_t{0});
}

TEST(topics_arrive_both_as_numerics_and_as_commands) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    h.feed(":irc.example.net 332 miracle #linux :Welcome to #linux");
    CHECK_EQ(h.channel("#linux")->topic(), "Welcome to #linux");

    h.feed(":alice!~a@host TOPIC #linux :New topic");
    CHECK_EQ(h.channel("#linux")->topic(), "New topic");

    const auto* topic = h.firstOf<miracle::ev::TopicChanged>();
    CHECK(topic != nullptr);
}

// --- outbound -------------------------------------------------------------

TEST(outbound_helpers_produce_the_expected_wire_form) {
    Harness h;
    h.registerNow();

    h.session.join("#linux");
    h.session.privmsg("#linux", "hello");
    h.session.action("#linux", "waves");
    h.session.notice("alice", "psst");
    h.session.part("#linux", "bye");
    h.session.quit("later");

    CHECK_EQ(h.sent, Params{
                         "JOIN #linux",
                         "PRIVMSG #linux :hello",
                         "PRIVMSG #linux :\001ACTION waves\001",
                         "NOTICE alice :psst",
                         "PART #linux :bye",
                         "QUIT :later",
                     });
}

TEST(join_with_a_key_and_part_without_a_reason) {
    Harness h;
    h.registerNow();
    h.session.join("#secret", "hunter2");
    h.session.part("#secret");
    CHECK_EQ(h.sent, Params{"JOIN #secret hunter2", "PART #secret"});
}

TEST(a_subscriber_ahead_of_the_transport_can_suppress_an_outgoing_message) {
    // The F5 mechanism, exercised end to end: this is what /halt will do.
    Harness h;
    h.registerNow();
    h.bus.subscribe(
        [](const miracle::Event& event) {
            const auto* out = std::get_if<miracle::ev::RawOut>(&event);
            if (out != nullptr && out->message.command == "PRIVMSG") {
                return miracle::Propagation::Halt;
            }
            return miracle::Propagation::Continue;
        },
        EventBus::kScriptPriority);

    CHECK(!h.session.privmsg("#linux", "blocked"));
    CHECK(h.session.join("#linux"));
    CHECK_EQ(h.sent, Params{"JOIN #linux"});
}

TEST(disconnecting_clears_the_model) {
    Harness h;
    h.registerNow();
    h.feed(":miracle!~m@host JOIN #linux");
    CHECK(h.channel("#linux") != nullptr);

    h.session.onDisconnected("connection reset");

    CHECK(!h.session.registered());
    CHECK(h.session.network().channels().empty());
    const auto* disconnected = h.firstOf<miracle::ev::Disconnected>();
    CHECK(disconnected != nullptr);
    if (disconnected != nullptr) {
        CHECK_EQ(disconnected->reason, "connection reset");
    }
}

TEST(an_unparseable_line_is_surfaced_rather_than_dropped) {
    Harness h;
    h.registerNow();
    h.feed("PR1VMSG #c :nonsense");

    const auto* error = h.firstOf<miracle::ev::ServerError>();
    CHECK(error != nullptr);
    CHECK_EQ(h.countOf<miracle::ev::RawIn>(), std::size_t{0});
}

TEST(every_inbound_line_is_published_raw) {
    Harness h;
    h.registerNow();
    h.feed(":alice!~a@host PRIVMSG #linux :hi");
    CHECK_EQ(h.countOf<miracle::ev::RawIn>(), std::size_t{1});
    CHECK_EQ(h.countOf<miracle::ev::ChannelMessage>(), std::size_t{1});
}

TEST(halting_a_raw_inbound_line_stops_interpretation) {
    Harness h;
    h.registerNow();
    h.bus.subscribe(
        [](const miracle::Event& event) {
            return std::holds_alternative<miracle::ev::RawIn>(event)
                       ? miracle::Propagation::Halt
                       : miracle::Propagation::Continue;
        },
        EventBus::kScriptPriority);

    h.feed(":alice!~a@host PRIVMSG #linux :hi");
    CHECK_EQ(h.countOf<miracle::ev::ChannelMessage>(), std::size_t{0});
}

TEST(numerics_are_published_even_when_also_handled) {
    Harness h;
    h.session.onConnected();
    h.events.clear();
    h.feed(":irc.example.net 001 miracle :Welcome");

    CHECK_EQ(h.countOf<miracle::ev::Registered>(), std::size_t{1});
    const auto* numeric = h.firstOf<miracle::ev::Numeric>();
    CHECK(numeric != nullptr);
    if (numeric != nullptr) {
        CHECK_EQ(numeric->code, 1);
        CHECK_EQ(numeric->text, "Welcome");
    }
}
