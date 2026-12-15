// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "miracle/eventbus.h"
#include "miracle/fish.h"
#include "miracle/network.h"

namespace miracle {

struct SessionConfig {
    std::string nick = "miracle";
    std::string user = "miracle";
    std::string realName = "MiracleIRC";
    std::string password;  ///< Server password, sent as PASS when set.

    /// What a CTCP VERSION reply announces. The GUI sets it to the real
    /// version string; a default keeps the headless client honest too.
    std::string version = "MiracleIRC";

    /// SASL PLAIN credentials. When `saslAccount` is set the client negotiates
    /// the `sasl` capability and authenticates before registration completes —
    /// the modern way to identify to services and locked networks, and how a
    /// login is meant to reach a network like Libera. Independent of
    /// `password` (PASS): a bouncer may want one, a network the other.
    std::string saslAccount;
    std::string saslPassword;

    /// Raw protocol lines sent the moment the socket connects, before NICK and
    /// USER — so a bouncer login like "PASS user:pass" reaches the server in
    /// time, which a post-registration perform is too late for. Each is parsed
    /// and sent as-is; the interface strips a leading "/quote" or "/raw".
    std::vector<std::string> connectCommands;

    /// Nicks to try in order when the server rejects one as taken. When these
    /// run out, an underscore is appended to the last attempt and so on.
    std::vector<std::string> alternativeNicks;
};

/// The protocol state machine.
///
/// Feed it lines with onLine(); it updates the model and publishes events.
/// It has no socket, no timer and no thread — a transport calls into it, and
/// subscribes to the bus for what to write back. That is what lets the whole
/// of registration, channel tracking and mode handling be tested by pushing
/// strings in and reading events out.
class Session {
public:
    Session(EventBus& bus, SessionConfig config);

    // --- transport tells us -----------------------------------------------

    /// The socket is up. Sends the registration burst.
    void onConnected();

    /// One inbound protocol line, with or without its terminator.
    void onLine(std::string_view line);

    void onDisconnected(std::string reason);

    // --- we tell the transport, via the bus -------------------------------

    /// Publishes the message as ev::RawOut. Returns false if a subscriber
    /// halted it, in which case nothing was sent.
    bool send(Message message);

    bool sendCommand(std::string command, std::vector<std::string> params,
                     bool trailing = false);

    bool join(std::string_view channel, std::string_view key = {});
    bool part(std::string_view channel, std::string_view reason = {});
    bool privmsg(std::string_view target, std::string_view text);
    bool notice(std::string_view target, std::string_view text);
    bool action(std::string_view target, std::string_view text);
    bool quit(std::string_view reason = {});

    // --- state ------------------------------------------------------------

    [[nodiscard]] const Network& network() const noexcept { return network_; }
    [[nodiscard]] Network& network() noexcept { return network_; }
    [[nodiscard]] const SessionConfig& config() const noexcept { return config_; }

    /// Replaces the identity (nick, alternatives, user, real name, password)
    /// used at registration. Meant to be set from the Connect dialog before a
    /// connection is opened; once registered, a nick change is a /nick, not
    /// this. Takes effect on the next onConnected().
    void setConfig(SessionConfig config) { config_ = std::move(config); }

    [[nodiscard]] bool registered() const noexcept { return registered_; }

    // --- FiSH encryption ----------------------------------------------------
    //
    // With a key set for a channel or a nick, what this session sends there —
    // PRIVMSG, NOTICE, actions and TOPIC — goes out encrypted, and what
    // arrives from there in FiSH form is decrypted before anything else sees
    // it, so events, highlights and scripts all get the plain text. A line
    // that starts with "+p " is sent as it is, without the prefix.

    /// Fills a buffer with random bytes: the CBC IVs and DH1080 private keys.
    /// Without one the session refuses to send in CBC or start an exchange,
    /// rather than encrypt with something predictable.
    using RandomSource = std::function<void(std::uint8_t* data, std::size_t size)>;
    void setRandomSource(RandomSource source) { random_ = std::move(source); }

    struct FishEntry {
        std::string target;  ///< As it was set, for showing.
        fish::Key key;
    };

    void setFishKey(std::string_view target, fish::Key key);
    bool removeFishKey(std::string_view target);
    [[nodiscard]] const fish::Key* fishKey(std::string_view target) const;
    /// Every key, keyed by the case-folded target.
    [[nodiscard]] const std::map<std::string, FishEntry>& fishKeys() const noexcept {
        return fishKeys_;
    }

    /// Sends DH1080_INIT to a nick. The key is set, and FishKeyExchanged
    /// published, when their DH1080_FINISH arrives. False without a random
    /// source or for a channel, where DH1080 means nothing.
    bool startKeyExchange(std::string_view nick, bool cbc = true);

    /// The IRCv3 capabilities the server agreed to, in the order it granted
    /// them. Empty on a server that does not speak CAP at all.
    [[nodiscard]] const std::vector<std::string>& capabilities() const noexcept {
        return capEnabled_;
    }

private:
    void handle(const Message& message);

    void handlePing(const Message& message);
    void handleWelcome(const Message& message);
    void handleISupport(const Message& message);
    void handleNickInUse(const Message& message);
    void handleNames(const Message& message);
    void handleEndOfNames(const Message& message);
    void handleTopicNumeric(const Message& message);
    void handleJoin(const Message& message);
    void handlePart(const Message& message);
    void handleKick(const Message& message);
    void handleQuit(const Message& message);
    void handleNick(const Message& message);
    void handleTopic(const Message& message);
    void handleMode(const Message& message);
    void handleCap(const Message& message);
    void handleChgHost(const Message& message);
    void handleAway(const Message& message);
    void handleAccount(const Message& message);

    /// The SASL exchange, run inside CAP negotiation once the `sasl` capability
    /// is granted. beginSasl sends the mechanism; handleAuthenticate answers
    /// the server's challenge with the credentials; finishSasl releases the
    /// held-open CAP END once the server reports the result (900/903 on
    /// success, 904/905/906/908 on failure — either way registration proceeds).
    void beginSasl();
    void handleAuthenticate(const Message& message);
    void finishSasl();

    /// Sends one CAP REQ for `wanted`, or ends negotiation when there is
    /// nothing to ask for.
    void requestCapabilities(const std::vector<std::string>& wanted);

    /// Sends CAP END, but only while registration is still suspended — a NEW
    /// or DEL arriving mid-session must not re-end a finished negotiation.
    void endCapNegotiation();

    /// What this client will ask for.
    ///
    /// Deliberately short. A capability changes what the server sends, and an
    /// unhandled change lands in code written before the change existed, so
    /// nothing goes in this list until something acts on it.
    [[nodiscard]] static const std::vector<std::string>& wantedCapabilities();

    void handlePrivmsg(const Message& message);
    void handleNotice(const Message& message);

    /// Handles a CTCP request (a PRIVMSG wrapped in \001 that is not ACTION):
    /// answers the ones it knows — VERSION, PING, TIME, CLIENTINFO — with a
    /// NOTICE, and publishes the request so the interface and DCC can see it.
    void handleCtcp(const Prefix& from, const std::string& target, std::string_view payload,
                    const std::string& time);

    /// Applies a MODE parameter list to a channel, consuming arguments
    /// according to what the server announced in CHANMODES and PREFIX.
    void applyChannelModes(Channel& channel, const Message& message);

    std::string nextNickAttempt();

    /// The encrypted form of an outbound message: nothing when it is not for
    /// a target with a key (send it as it is), or the lines to send instead —
    /// none at all when it cannot be encrypted safely.
    std::optional<std::vector<Message>> encryptOutgoing(const Message& message);

    /// Decrypts a FiSH line in place; true if something was decrypted.
    bool decryptIncoming(Message& message) const;

    void handleKeyExchange(const std::string& nick, const fish::KeyExchangeMessage& exchange);
    [[nodiscard]] std::string foldTarget(std::string_view target) const;

    /// Spends one automatic CTCP reply, if there is one to spend. See
    /// ctcpAllowance_.
    bool takeCtcpReply();

    EventBus& bus_;
    SessionConfig config_;
    Network network_;
    bool registered_ = false;
    std::size_t nickAttempt_ = 0;

    /// True from CAP LS until CAP END, i.e. while registration is suspended.
    bool capNegotiating_ = false;
    std::vector<std::string> capOffered_;  ///< Accumulated across a multiline LS.
    std::vector<std::string> capEnabled_;
    std::size_t capRequests_ = 0;  ///< Outstanding REQs still awaiting ACK or NAK.
    std::string pendingNick_;

    /// SASL holds CAP END open while it runs, so registration waits for the
    /// authentication result rather than racing past it.
    bool saslInProgress_ = false;

    /// Automatic CTCP replies are rationed: a handful at once, then one every
    /// couple of seconds. Each reply is a line a stranger made us send, and
    /// without a limit a burst of requests — to us, or to a channel we sit in
    /// — is enough to have the server drop us for flooding. Requests past the
    /// limit are still published; they are simply not answered.
    double ctcpAllowance_ = kCtcpBurst;
    std::chrono::steady_clock::time_point ctcpRefilled_ = std::chrono::steady_clock::now();
    static constexpr double kCtcpBurst = 4.0;
    static constexpr double kCtcpSecondsPerReply = 2.0;

    /// Channels whose NAMES burst is still arriving. The user list is rebuilt
    /// from scratch on 366 rather than merged, so that a re-issued /names
    /// cannot leave stale members behind.
    std::vector<std::pair<std::string, std::vector<User>>> namesInFlight_;

    RandomSource random_;
    std::map<std::string, FishEntry> fishKeys_;
    /// Our half of exchanges we started, by folded nick, until FINISH comes.
    std::map<std::string, std::pair<std::unique_ptr<fish::Dh1080>, bool>> pendingExchanges_;
    /// Set while the line being handled arrived encrypted, so the events it
    /// produces can say so.
    bool incomingEncrypted_ = false;
};

}  // namespace miracle
