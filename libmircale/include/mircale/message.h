// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "mircale/tags.h"

namespace mircale {

/// The sender of a message: either a server name, or a nick with optional
/// user and host parts.
///
/// The wire form is ambiguous by design — `:tolkien.freenode.net` and a nick
/// that happens to contain dots are indistinguishable without context, so
/// isServer() is a heuristic on shape, not a guarantee. Callers that need
/// certainty should compare against the server name learned at registration.
struct Prefix {
    std::string nick;  ///< Server name when user and host are both empty.
    std::string user;
    std::string host;

    [[nodiscard]] bool empty() const noexcept {
        return nick.empty() && user.empty() && host.empty();
    }

    /// True when the prefix carries no user/host part, which on a well-behaved
    /// network means it came from the server rather than another client.
    [[nodiscard]] bool isServer() const noexcept { return user.empty() && host.empty(); }

    /// Rebuilds the wire form: nick[!user][@host].
    [[nodiscard]] std::string str() const;

    [[nodiscard]] bool operator==(const Prefix& other) const noexcept {
        return nick == other.nick && user == other.user && host == other.host;
    }
};

/// One parsed IRC protocol line.
///
/// Layout follows RFC 1459/2812 as extended by IRCv3:
///
///     [@tags] [:prefix] COMMAND [params...] [:trailing]
///
/// The trailing parameter is not distinguished from the others once parsed —
/// it is simply the last element of params, and is the only one permitted to
/// contain spaces. serialize() re-derives the colon from that rule.
struct Message {
    Tags tags;
    Prefix prefix;                     ///< Empty when the line carried none.
    std::string command;               ///< Normalised to upper case.
    std::vector<std::string> params;

    /// Whether the last parameter was written in trailing form, introduced by
    /// a colon. The RFC attaches no meaning to the distinction — `JOIN #chan`
    /// and `JOIN :#chan` request the same thing — but the colon is not free
    /// to drop: it is conventional on message text and absent on channel
    /// names, and a client that relays what it received should reproduce what
    /// it saw. parse() records it; serialize() honours it, and adds the colon
    /// regardless when the parameter could not otherwise be read back.
    bool trailing = false;

    [[nodiscard]] bool hasPrefix() const noexcept { return !prefix.empty(); }

    /// True when the command is a three-digit server reply such as 001 or 353.
    [[nodiscard]] bool isNumeric() const noexcept;

    /// The numeric reply code, or -1 when the command is not numeric.
    [[nodiscard]] int numeric() const noexcept;

    /// Parameter at `index`, or "" when out of range. Saves callers from
    /// bounds-checking every optional trailing argument by hand.
    [[nodiscard]] std::string_view param(std::size_t index) const noexcept;

    /// Equality is over the wire form, `trailing` included, so that two
    /// messages comparing equal are guaranteed to serialize identically.
    [[nodiscard]] bool operator==(const Message& other) const noexcept {
        return tags == other.tags && prefix == other.prefix && command == other.command &&
               params == other.params && trailing == other.trailing;
    }
};

}  // namespace mircale
