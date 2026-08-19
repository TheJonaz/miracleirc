// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>

namespace mircale {

/// How a network folds case when comparing nicks and channel names.
///
/// This is not a detail that can be deferred. IRC nicks and channels are
/// case-insensitive, but *which* characters fold is a per-network setting
/// announced in ISUPPORT, and getting it wrong means `Nick[Away]` and
/// `nick{away}` are treated as two different people on the networks where
/// they are one. Every comparison of a nick or channel name in the codebase
/// goes through here.
enum class CaseMapping {
    /// A–Z only. Announced as `ascii`.
    Ascii,
    /// A–Z plus []\\~ folding to {}|^. The IRC default, and what a server
    /// means when it announces nothing at all.
    Rfc1459,
    /// A–Z plus []\\ folding to {}| — as Rfc1459 but leaving ~ alone.
    /// Announced as `rfc1459-strict`.
    StrictRfc1459,
};

/// Parses an ISUPPORT CASEMAPPING value. Unknown names fall back to Rfc1459,
/// which is the protocol default.
[[nodiscard]] CaseMapping caseMappingFromName(std::string_view name) noexcept;

/// The ISUPPORT spelling of a mapping.
[[nodiscard]] std::string_view caseMappingName(CaseMapping mapping) noexcept;

/// Folds one character to its lower-case form under `mapping`.
[[nodiscard]] char foldChar(char c, CaseMapping mapping) noexcept;

/// Folds a whole string. Use for map keys; use iequals() for one-off
/// comparisons, which avoids the allocation.
[[nodiscard]] std::string fold(std::string_view text, CaseMapping mapping);

/// Case-insensitive comparison under `mapping`, without allocating.
[[nodiscard]] bool iequals(std::string_view a, std::string_view b,
                           CaseMapping mapping) noexcept;

}  // namespace mircale
