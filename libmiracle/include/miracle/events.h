// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

#include "miracle/fish.h"
#include "miracle/message.h"

namespace miracle::ev {

// Everything that happens on a connection, in both directions.
//
// RawIn and RawOut carry the unmodified protocol line and are published for
// every message. The decoded events that follow are conveniences on top: a
// subscriber that wants the whole protocol takes RawIn, one that only cares
// about chat takes ChannelMessage. Both see the same traffic.

struct Connecting {
    std::string host;
    std::uint16_t port = 6697;
    bool tls = true;
};

/// The transport is up. Registration has not happened yet.
struct Connected {};

/// The server accepted us — 001 has arrived and `nick` is confirmed.
struct Registered {
    std::string nick;
};

struct Disconnected {
    std::string reason;
};

/// One inbound protocol line, before any interpretation.
struct RawIn {
    Message message;
};

/// One outbound protocol line, before it reaches the transport. A subscriber
/// at a priority ahead of the transport can inspect it, and halting the event
/// prevents it from being sent at all — this is what /halt in a script will
/// hook into.
struct RawOut {
    Message message;
};

struct ChannelMessage {
    Prefix from;
    std::string channel;
    std::string text;
    bool action = false;  ///< True for CTCP ACTION, i.e. /me.
    std::string time;  ///< IRCv3 server-time tag (ISO 8601), empty if absent.
    bool encrypted = false;  ///< Arrived FiSH-encrypted and was decrypted.
};

struct PrivateMessage {
    Prefix from;
    std::string text;
    bool action = false;
    std::string time;  ///< IRCv3 server-time tag (ISO 8601), empty if absent.
    bool encrypted = false;  ///< Arrived FiSH-encrypted and was decrypted.
};

struct NoticeMessage {
    Prefix from;
    std::string target;  ///< Channel or our own nick.
    std::string text;
    std::string time;  ///< IRCv3 server-time tag (ISO 8601), empty if absent.
    bool encrypted = false;  ///< Arrived FiSH-encrypted and was decrypted.
};

/// A CTCP request other than ACTION — VERSION, PING, TIME, DCC and the rest.
/// The session answers the ones it knows on its own; this is published so the
/// interface can show that it happened, and so DCC can be handled above.
struct CtcpRequest {
    Prefix from;
    std::string target;   ///< Channel or our own nick.
    std::string command;  ///< Upper case: VERSION, PING, DCC...
    std::string args;
    std::string time;
};

/// A reply to a CTCP request we sent, arriving as a NOTICE.
struct CtcpReply {
    Prefix from;
    std::string command;
    std::string args;
    std::string time;
};

struct Joined {
    Prefix who;
    std::string channel;
    bool self = false;
    std::string time;  ///< IRCv3 server-time tag (ISO 8601), empty if absent.
};

struct Parted {
    Prefix who;
    std::string channel;
    std::string reason;
    bool self = false;
    std::string time;  ///< IRCv3 server-time tag (ISO 8601), empty if absent.
};

struct Kicked {
    Prefix by;
    std::string channel;
    std::string who;
    std::string reason;
    bool self = false;
    std::string time;  ///< IRCv3 server-time tag (ISO 8601), empty if absent.
};

struct Quit {
    Prefix who;
    std::string reason;
    std::vector<std::string> channels;  ///< Channels we shared with them.
    std::string time;  ///< IRCv3 server-time tag (ISO 8601), empty if absent.
};

struct NickChanged {
    Prefix who;
    std::string from;
    std::string to;
    bool self = false;
    std::string time;  ///< IRCv3 server-time tag (ISO 8601), empty if absent.
};

struct TopicChanged {
    Prefix who;  ///< Empty when the topic came from a 332 numeric on join.
    std::string channel;
    std::string topic;
    std::string time;  ///< IRCv3 server-time tag (ISO 8601), empty if absent.
    bool encrypted = false;  ///< Arrived FiSH-encrypted and was decrypted.
};

struct ModesChanged {
    Prefix who;
    std::string target;  ///< Channel name, or our nick for a user mode.
    std::string modes;   ///< The mode string as sent, e.g. "+oo-v".
    std::vector<std::string> args;
    std::string time;  ///< IRCv3 server-time tag (ISO 8601), empty if absent.
};

/// The name list for a channel is complete — 366 has arrived. The channel's
/// user list is only trustworthy from this point.
struct NamesComplete {
    std::string channel;
};

/// Any numeric reply, including ones with no dedicated event.
struct Numeric {
    int code = 0;
    std::string text;  ///< The trailing parameter, which is usually the prose.
    std::vector<std::string> params;
};

/// The set of IRCv3 capabilities in force has changed: negotiated at
/// registration, or altered later by a CAP NEW or CAP DEL.
struct CapabilitiesChanged {
    std::vector<std::string> enabled;
};

/// A DH1080 key exchange finished and the key is now in use for `nick`.
/// `initiatedByUs` is false when the peer started it, which also means a key
/// we held for them may just have been replaced.
struct FishKeyExchanged {
    std::string nick;
    fish::Key key;
    bool initiatedByUs = false;
};

/// A DH1080 key exchange could not be completed.
struct FishKeyExchangeFailed {
    std::string nick;
    std::string reason;
};

/// A server ERROR line, which always precedes a disconnection.
struct ServerError {
    std::string text;
};

using Event = std::variant<Connecting, Connected, Registered, Disconnected, RawIn, RawOut,
                           ChannelMessage, PrivateMessage, NoticeMessage, CtcpRequest, CtcpReply,
                           Joined, Parted, Kicked, Quit, NickChanged, TopicChanged, ModesChanged,
                           NamesComplete, Numeric, CapabilitiesChanged, ServerError,
                           FishKeyExchanged, FishKeyExchangeFailed>;

/// A one-line rendering, for logs and the headless client.
[[nodiscard]] std::string describe(const Event& event);

}  // namespace miracle::ev

namespace miracle {
using ev::Event;
}
