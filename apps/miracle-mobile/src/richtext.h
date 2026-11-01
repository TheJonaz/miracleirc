// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QString>

#include <string_view>

namespace miracle::mobile {

/// The colours a line is drawn against, so that "default" in a mIRC colour
/// run, and the reverse attribute, resolve to something readable.
struct Ink {
    QColor foreground{0xe6, 0xe6, 0xe6};
    QColor background{0x12, 0x18, 0x24};
    QColor link{0x6c, 0xb6, 0xff};
};

/// Turns one line of IRC text, control codes and all, into the HTML subset a
/// Qt Quick Text renders: colours, bold, italic, underline, strike-through,
/// and links for URLs and channels. A channel link's href is "chan:#name",
/// for the view to join rather than hand to a browser. `linkify` is off for
/// lines the client writes about hostmasks, where a user@host is not an
/// address anyone can write to.
[[nodiscard]] QString toHtml(std::string_view raw, std::string_view chanTypes, const Ink& ink,
                             bool linkify = true);

/// A stable colour for a nick, readable on a dark background.
[[nodiscard]] QColor nickColor(const QString& nick);

}  // namespace miracle::mobile
