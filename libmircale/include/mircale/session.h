// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "mircale/eventbus.h"
#include "mircale/network.h"

namespace mircale {

struct SessionConfig {
    std::string nick = "mircale";
    std::string user = "mircale";
    std::string realName = "MircaleIRC";
    std::string password;  ///< Server password, sent as PASS when set.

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
    [[nodiscard]] bool registered() const noexcept { return registered_; }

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
    void handlePrivmsg(const Message& message);
    void handleNotice(const Message& message);

    /// Applies a MODE parameter list to a channel, consuming arguments
    /// according to what the server announced in CHANMODES and PREFIX.
    void applyChannelModes(Channel& channel, const Message& message);

    std::string nextNickAttempt();

    EventBus& bus_;
    SessionConfig config_;
    Network network_;
    bool registered_ = false;
    std::size_t nickAttempt_ = 0;
    std::string pendingNick_;

    /// Channels whose NAMES burst is still arriving. The user list is rebuilt
    /// from scratch on 366 rather than merged, so that a re-issued /names
    /// cannot leave stale members behind.
    std::vector<std::pair<std::string, std::vector<User>>> namesInFlight_;
};

}  // namespace mircale
