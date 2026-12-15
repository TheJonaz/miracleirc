// SPDX-License-Identifier: GPL-3.0-or-later

// FiSH inside the session: what goes out to a target with a key is encrypted,
// what comes in encrypted is plain text by the time any event carries it, and
// two sessions can agree on a key with DH1080 by passing their notices across.

#include "miracle/fishmodule.h"
#include "miracle/session.h"
#include "support.h"

#include <cstring>

using miracle::EventBus;
using miracle::Session;
using miracle::SessionConfig;
namespace ev = miracle::ev;
namespace fish = miracle::fish;

namespace {

struct Peer {
    EventBus bus;
    Session session;
    std::vector<miracle::Event> events;
    std::vector<std::string> sent;
    std::uint8_t counter = 0;
    miracle::FishModule* mod = nullptr;

    explicit Peer(const std::string& nick) : session(bus, config(nick)) {
        bus.observe([this](const miracle::Event& event) { events.push_back(event); });
        bus.observe(
            [this](const miracle::Event& event) {
                if (const auto* out = std::get_if<ev::RawOut>(&event)) {
                    sent.push_back(serialize(out->message));
                }
            },
            EventBus::kTransportPriority);
        // Deterministic but varying, so two IVs in a row differ.
        auto module = std::make_shared<miracle::FishModule>(
            session, [this](std::uint8_t* data, std::size_t size) {
                for (std::size_t i = 0; i < size; ++i) {
                    data[i] = static_cast<std::uint8_t>(++counter * 37 + i);
                }
            });
        mod = module.get();
        session.addModule(module);
        session.onConnected();
        session.onLine(":irc.example.net 001 " + nick + " :Welcome");
        session.onLine(":irc.example.net 005 " + nick +
                       " CHANTYPES=# PREFIX=(ov)@+ NETWORK=Example :are supported");
        sent.clear();
        events.clear();
    }

    static SessionConfig config(const std::string& nick) {
        SessionConfig c;
        c.nick = nick;
        return c;
    }

    template <typename T>
    [[nodiscard]] const T* last() const {
        for (auto it = events.rbegin(); it != events.rend(); ++it) {
            if (const T* found = std::get_if<T>(&*it)) {
                return found;
            }
        }
        return nullptr;
    }
};

/// The text after " :" of a sent line.
std::string trailing(const std::string& line) {
    const std::size_t at = line.find(" :");
    return at == std::string::npos ? std::string() : line.substr(at + 2);
}

}  // namespace

TEST(fish_session_sends_plain_without_a_key) {
    Peer alice("alice");
    alice.session.privmsg("#secret", "hello");
    CHECK_EQ(alice.sent.size(), std::size_t(1));
    CHECK_EQ(alice.sent[0], std::string("PRIVMSG #secret :hello"));
}

TEST(fish_session_encrypts_to_a_target_with_a_key) {
    Peer alice("alice");
    alice.mod->setKey("#Secret", *fish::parseKey("hunter2"));
    alice.session.privmsg("#secret", "hello");  // case folded: same channel
    CHECK_EQ(alice.sent.size(), std::size_t(1));
    const std::string text = trailing(alice.sent[0]);
    CHECK(text.rfind("+OK *", 0) == 0);
    CHECK_EQ(fish::decrypt("hunter2", text).value_or("?"), std::string("hello"));
}

TEST(fish_session_encrypts_actions_inside_the_ctcp) {
    Peer alice("alice");
    alice.mod->setKey("bob", *fish::parseKey("ecb:k"));
    alice.session.action("bob", "waves");
    const std::string text = trailing(alice.sent.at(0));
    CHECK(text.rfind("\001ACTION +OK ", 0) == 0);
    CHECK(text.back() == '\001');
}

TEST(fish_session_plain_prefix_and_other_ctcp_go_in_the_clear) {
    Peer alice("alice");
    alice.mod->setKey("#c", *fish::parseKey("k"));
    alice.session.privmsg("#c", "+p not secret");
    alice.session.privmsg("#c", "\001VERSION\001");
    CHECK_EQ(alice.sent.at(0), std::string("PRIVMSG #c :not secret"));
    CHECK_EQ(alice.sent.at(1), std::string("PRIVMSG #c :\001VERSION\001"));
}

TEST(fish_session_splits_long_lines) {
    Peer alice("alice");
    alice.mod->setKey("#c", *fish::parseKey("k"));
    alice.session.privmsg("#c", std::string(500, 'x'));
    CHECK_EQ(alice.sent.size(), std::size_t(3));
    std::string joined;
    for (const std::string& line : alice.sent) {
        CHECK(line.size() < 400);
        joined += fish::decrypt("k", trailing(line)).value_or("?");
    }
    CHECK_EQ(joined, std::string(500, 'x'));
}

TEST(fish_session_refuses_cbc_without_randomness) {
    EventBus bus;
    Session session(bus, Peer::config("alice"));
    std::vector<std::string> sent;
    bus.observe([&](const miracle::Event& event) {
        if (const auto* out = std::get_if<ev::RawOut>(&event)) {
            sent.push_back(serialize(out->message));
        }
    });
    auto module = std::make_shared<miracle::FishModule>(session);
    session.addModule(module);
    module->setKey("#c", *fish::parseKey("k"));
    CHECK(!session.privmsg("#c", "would have leaked"));
    CHECK(sent.empty());
}

TEST(fish_session_without_the_module_leaves_ciphertext_alone) {
    Peer alice("alice");
    alice.mod->setKey("#c", *fish::parseKey("k"));
    CHECK(alice.session.removeModule("fish"));
    CHECK(alice.session.module("fish") == nullptr);
    const std::array<std::uint8_t, 8> iv{1, 2, 3, 4, 5, 6, 7, 8};
    const std::string wire = fish::encrypt({"k", true}, "psst", iv);
    alice.session.onLine(":bob!b@host PRIVMSG #c :" + wire);
    const auto* message = alice.last<ev::ChannelMessage>();
    CHECK(message != nullptr);
    CHECK_EQ(message->text, wire);
    CHECK(!message->encrypted);
    alice.session.privmsg("#c", "plain");
    CHECK_EQ(alice.sent.back(), std::string("PRIVMSG #c :plain"));
    // An exchange is an ordinary notice now: shown, never answered.
    alice.sent.clear();
    alice.session.onLine(":bob!b@host NOTICE alice :DH1080_INIT " + std::string(180, 'A'));
    CHECK(alice.sent.empty());
    CHECK(alice.last<ev::NoticeMessage>() != nullptr);
}

TEST(fish_session_decrypts_before_publishing) {
    Peer alice("alice");
    alice.mod->setKey("#c", *fish::parseKey("k"));
    const std::array<std::uint8_t, 8> iv{9, 9, 9, 9, 9, 9, 9, 9};
    alice.session.onLine(":bob!b@host PRIVMSG #c :" + fish::encrypt({"k", true}, "psst", iv));
    const auto* message = alice.last<ev::ChannelMessage>();
    CHECK(message != nullptr);
    CHECK_EQ(message->text, std::string("psst"));
    CHECK(message->encrypted);

    alice.session.onLine(":bob!b@host PRIVMSG #c :in the clear");
    CHECK(!alice.last<ev::ChannelMessage>()->encrypted);

    alice.session.onLine(":irc.example.net 332 alice #c :" + fish::encrypt({"k", false}, "a topic", iv));
    CHECK_EQ(alice.last<ev::TopicChanged>()->topic, std::string("a topic"));
    CHECK(alice.last<ev::TopicChanged>()->encrypted);
}

TEST(fish_session_private_lines_use_the_senders_key) {
    Peer alice("alice");
    alice.mod->setKey("bob", *fish::parseKey("bobkey"));
    const std::array<std::uint8_t, 8> iv{};
    alice.session.onLine(":bob!b@host PRIVMSG alice :\001ACTION " +
                         fish::encrypt({"bobkey", true}, "nods", iv) + "\001");
    const auto* message = alice.last<ev::PrivateMessage>();
    CHECK(message != nullptr);
    CHECK(message->action);
    CHECK_EQ(message->text, std::string("nods"));
    CHECK(message->encrypted);
}

TEST(fish_session_dh1080_between_two_sessions) {
    Peer alice("alice");
    Peer bob("bob");
    CHECK(alice.mod->startKeyExchange("bob"));
    const std::string init = trailing(alice.sent.at(0));
    CHECK(init.rfind("DH1080_INIT ", 0) == 0);
    CHECK(init.size() >= 191 && init.size() <= 199);  // what FiSH-irssi insists on

    bob.session.onLine(":alice!a@host NOTICE bob :" + init);
    CHECK(bob.last<ev::NoticeMessage>() == nullptr);  // not shown as a notice
    const auto* bobDone = bob.last<ev::FishKeyExchanged>();
    CHECK(bobDone != nullptr);
    CHECK(!bobDone->initiatedByUs);
    CHECK(bobDone->key.cbc);
    const std::string finish = trailing(bob.sent.at(0));
    CHECK(finish.rfind("DH1080_FINISH ", 0) == 0);

    alice.session.onLine(":bob!b@host NOTICE alice :" + finish);
    const auto* aliceDone = alice.last<ev::FishKeyExchanged>();
    CHECK(aliceDone != nullptr);
    CHECK(aliceDone->initiatedByUs);
    CHECK_EQ(aliceDone->key.secret, bobDone->key.secret);
    CHECK_EQ(aliceDone->key.secret.size(), std::size_t(43));

    // And the key works: alice says something, bob reads it.
    alice.sent.clear();
    alice.session.privmsg("bob", "it worked");
    bob.session.onLine(":alice!a@host PRIVMSG bob :" + trailing(alice.sent.at(0)));
    CHECK_EQ(bob.last<ev::PrivateMessage>()->text, std::string("it worked"));
}

TEST(fish_session_ignores_an_unasked_finish) {
    Peer alice("alice");
    const fish::Dh1080 stranger(std::vector<std::uint8_t>(135, 7));
    alice.session.onLine(":mallory!m@host NOTICE alice :DH1080_FINISH " + stranger.publicKey());
    CHECK(alice.mod->key("mallory") == nullptr);
    CHECK(alice.last<ev::FishKeyExchangeFailed>() != nullptr);
}
