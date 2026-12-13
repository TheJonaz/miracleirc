// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QFont>
#include <QString>
#include <QVector>

#include <vector>

#include "miracle/format.h"

namespace miracle::gui {

/// What each kind of line is, which decides how it is coloured and prefixed.
enum class LineKind {
    Message,   ///< Someone said something.
    OwnMessage,///< We said something.
    Action,    ///< /me
    Notice,
    Join,
    Part,
    Quit,
    Kick,
    NickChange,
    Mode,
    Topic,
    Server,    ///< Numerics and server chatter.
    Error,
    Raw,       ///< Protocol echo, shown only when asked for.
};

/// Colours and fonts for a chat view.
///
/// The palette in format.h is protocol data and never changes; this is the
/// part that does. Kept as a plain struct so a future options dialog can edit
/// it and hand it back, and so the two built-in variants are just functions.
struct Theme {
    QColor background;
    QColor foreground;
    QColor dim;          ///< Timestamps, and text that should recede.
    QColor selection;
    QColor selectionText;
    QColor link;
    QColor ownNick;
    QColor otherNick;

    /// Member-list colours by rank. A plain member is drawn in `foreground`;
    /// these three lift the ones who are not. `nickOper` is for the ranks a
    /// network hands its operators and services — owner and admin — which is
    /// as close as the member list can come to "an IRC operator".
    QColor nickOp;
    QColor nickVoice;
    QColor nickOper;

    /// The server list's activity marks: a channel where someone has spoken,
    /// one where only events have happened, and one where the user's own nick
    /// was said. Three states rather than two, because "someone talked" and
    /// "someone joined" are worth telling apart at a glance.
    QColor activityMessage;
    QColor activityEvent;
    QColor activityHighlight;

    QColor join;
    QColor part;
    QColor notice;
    QColor error;
    QColor server;
    QColor action;
    QColor mode;

    QFont font;

    /// A soft neon bloom behind the text (retired — it blurred the text; kept
    /// as a switch in case a non-blurring glow is built later). Off everywhere.
    bool glow = false;

    /// The most solid any panel is drawn, in percent. 100 leaves the panels to
    /// the transparency sliders alone; the Transparent theme lowers it, so the
    /// desktop shows through without the sliders being touched, and a slider
    /// set lower still wins.
    int maxOpacity = 100;

    /// Per-nick colours. When non-empty, a nick in a message — and a plain
    /// member in the list — is coloured by hashing it into this palette, so
    /// each person keeps a stable colour of their own (as NorthernIRC does).
    /// Empty means the flat behaviour: everyone in `otherNick`.
    QVector<QColor> nickPalette;

    /// The colour for `nick`: a stable pick from `nickPalette` when there is
    /// one, otherwise `otherNick`. The hash folds case so a nick keeps its
    /// colour through a case change.
    [[nodiscard]] QColor nickColor(const QString& nick) const;

    /// Resolves a wire colour against this theme, substituting the theme's
    /// own foreground or background where the text asked for the default.
    [[nodiscard]] QColor resolve(const Color& color, bool isBackground) const;

    /// The colour a line of this kind is drawn in when the text itself
    /// carries no colour of its own.
    [[nodiscard]] QColor colorFor(LineKind kind) const;

    [[nodiscard]] static Theme dark();
    [[nodiscard]] static Theme light();

    /// mIRC's own classic look: black on white, with the event colours taken
    /// from the standard sixteen rather than chosen freely.
    [[nodiscard]] static Theme mirc();

    /// NorthernIRC: the palette of the NorthernIRC web client — a dark navy
    /// ground with light text, gold ops (@), green voice (+), and per-nick
    /// colours in a bright blue/pink/purple set.
    [[nodiscard]] static Theme northern();

    /// Transparent: the panels are see-through glass over the desktop, at most
    /// 55% solid, with bright text and per-nick colours strong enough to read
    /// over whatever wallpaper sits behind them.
    [[nodiscard]] static Theme transparent();

    /// One editable colour of a theme: a stable id to save it under, a label a
    /// person reads, and the member it addresses. The Colors options page and
    /// the code that loads saved overrides both walk this one list, so the two
    /// can never fall out of step over what is editable or what it is called.
    struct ColorRole {
        const char* id;
        const char* label;
        QColor Theme::* member;
    };
    [[nodiscard]] static const std::vector<ColorRole>& colorRoles();
};

}  // namespace miracle::gui
