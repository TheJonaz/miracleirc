// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mircale/casemap.h"
#include "mircale/message.h"

namespace mircale {

/// The channel status prefixes this network uses, from `PREFIX=(ov)@+`.
///
/// The two strings are parallel: modes[i] is granted by, and displayed as,
/// prefixes[i]. They are ordered most privileged first, which is also the
/// order a nick list sorts by.
struct PrefixMap {
    std::string modes = "ov";      ///< Mode letters, e.g. "ov".
    std::string prefixes = "@+";   ///< Display characters, e.g. "@+".

    [[nodiscard]] bool isMode(char mode) const noexcept;
    [[nodiscard]] bool isPrefix(char prefix) const noexcept;

    /// The display character for a mode letter, or '\0' if it is not a status
    /// mode on this network.
    [[nodiscard]] char prefixForMode(char mode) const noexcept;

    /// The mode letter for a display character, or '\0'.
    [[nodiscard]] char modeForPrefix(char prefix) const noexcept;

    /// Sort key for a prefix: 0 is the most privileged. Unknown prefixes sort
    /// after every known one.
    [[nodiscard]] int rank(char prefix) const noexcept;

    /// Given a user's prefix string, the one to display. Returns '\0' when
    /// the user holds no status.
    [[nodiscard]] char highest(std::string_view heldPrefixes) const noexcept;

    /// Replaces both strings from a `(ov)@+` value. Leaves the map untouched
    /// and returns false if the value is malformed.
    bool assign(std::string_view value);
};

/// Which channel modes take a parameter, from
/// `CHANMODES=eIbq,k,flj,CFLMPQScgimnprstz`.
///
/// Without this a MODE line cannot be applied: whether `+l` consumes the next
/// argument is a per-network fact, and guessing desynchronises every mode
/// that follows on the same line.
struct ChanModes {
    std::string list = "b";          ///< Type A: list-valued, always a parameter.
    std::string param = "k";         ///< Type B: always a parameter.
    std::string paramOnSet = "l";    ///< Type C: a parameter only when setting.
    std::string flag = "imnpst";     ///< Type D: never a parameter.

    enum class Kind { List, Param, ParamOnSet, Flag, Unknown };

    [[nodiscard]] Kind kindOf(char mode) const noexcept;

    /// Whether applying `mode` consumes an argument in the given direction.
    [[nodiscard]] bool takesParam(char mode, bool adding) const noexcept;

    /// Replaces all four groups from a comma-separated value. Returns false
    /// and leaves the object untouched if there are not at least four groups.
    bool assign(std::string_view value);
};

/// Everything the server told us about itself in its 005 replies.
///
/// Defaults are the protocol's, so the object is usable before a single 005
/// arrives — which matters, because a client has to handle traffic during
/// registration.
class ISupport {
public:
    /// Applies one RPL_ISUPPORT (005) message. Parameters before the last are
    /// the tokens; the trailing "are supported by this server" is ignored.
    void apply(const Message& message);

    /// Applies a single `KEY=value`, `KEY`, or `-KEY` token.
    void applyToken(std::string_view token);

    /// Back to protocol defaults, for a fresh connection.
    void reset();

    [[nodiscard]] bool has(std::string_view key) const noexcept;

    /// The raw announced value, or "" when the key was not sent. A valueless
    /// token such as `EXCEPTS` yields "".
    [[nodiscard]] std::string_view raw(std::string_view key) const noexcept;

    /// The announced value parsed as a number, or `fallback` when the key is
    /// absent or not a number.
    [[nodiscard]] int number(std::string_view key, int fallback) const noexcept;

    [[nodiscard]] CaseMapping caseMapping() const noexcept { return caseMapping_; }
    [[nodiscard]] const PrefixMap& prefixes() const noexcept { return prefixes_; }
    [[nodiscard]] const ChanModes& chanModes() const noexcept { return chanModes_; }
    [[nodiscard]] std::string_view chanTypes() const noexcept { return chanTypes_; }
    [[nodiscard]] std::string_view networkName() const noexcept { return network_; }

    /// Whether `target` names a channel rather than a user, per CHANTYPES.
    [[nodiscard]] bool isChannel(std::string_view target) const noexcept;

    [[nodiscard]] const std::vector<std::pair<std::string, std::string>>& all() const noexcept {
        return tokens_;
    }

private:
    void setToken(std::string key, std::string value);
    void clearToken(std::string_view key);

    std::vector<std::pair<std::string, std::string>> tokens_;
    CaseMapping caseMapping_ = CaseMapping::Rfc1459;
    PrefixMap prefixes_;
    ChanModes chanModes_;
    std::string chanTypes_ = "#&";
    std::string network_;
};

}  // namespace mircale
