// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace miracle {

/// What a detected span points at, so the view layer can pick an action.
///
/// Nick is declared here but never produced by detectLinks(): deciding that a
/// word names somebody needs the channel member list, which lives in the
/// session layer. That layer can fill in Link values of its own rather than
/// inventing a parallel type, which is the only reason the enumerator exists.
enum class LinkKind {
    Url,
    Channel,
    Email,
    Nick,
};

/// One clickable span of a rendered line.
///
/// begin and length are byte offsets into the exact text handed to
/// detectLinks(), never character counts. The renderer indexes the same
/// buffer, so counting code points here would only have to be undone there;
/// multi-byte UTF-8 is passed through untouched and lands inside a span or
/// outside it, never split.
struct Link {
    LinkKind kind = LinkKind::Url;
    std::size_t begin = 0;    ///< Byte offset of the first byte of the match.
    std::size_t length = 0;   ///< Byte length of the match.

    /// Where a click should go, which is not always what was typed:
    ///  - scheme'd URL   the matched text verbatim
    ///  - bare www host  "https://" prepended
    ///  - email          "mailto:" prepended
    ///  - channel        the channel name as matched
    std::string target;
};

/// Finds the clickable spans in one line of chat text.
///
/// The text is expected to have had mIRC formatting codes stripped already —
/// this runs on every rendered line, so it does one linear pass over bytes and
/// hand-rolls its scanning rather than paying for std::regex.
///
/// chanTypes is the network's CHANTYPES from ISUPPORT. It is a parameter and
/// not a constant because a network that only serves '#' should not light up
/// "&foo" as a channel the user cannot join.
///
/// Results are sorted by begin and never overlap. Where two candidates would
/// overlap the one starting earlier wins, and on an equal start the longer
/// one; an exact tie goes to the more specific reading, so "www.a@b.com" is
/// reported as an email rather than as a host. That rule is also what keeps
/// "mailto:me@example.com" from being reported twice.
[[nodiscard]] std::vector<Link> detectLinks(std::string_view text,
                                            std::string_view chanTypes = "#&");

}  // namespace miracle
