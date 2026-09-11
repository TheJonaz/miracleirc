// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QFont>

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

    QColor join;
    QColor part;
    QColor notice;
    QColor error;
    QColor server;
    QColor action;
    QColor mode;

    QFont font;

    /// A soft neon bloom behind the text: the chat view redraws each line
    /// offset at low opacity, so every glyph gets a faint halo in its own
    /// colour. Off for the flat themes; on for Neon, where it is the point.
    bool glow = false;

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

    /// Neon: bright white on deep midnight blue, with electric cyan and violet
    /// accents. The body text stays crisp and readable; the glow is spent on
    /// nicks, links and events, not on what you actually read.
    [[nodiscard]] static Theme neon();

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
