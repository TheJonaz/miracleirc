// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/theme.h"

#include <QFontDatabase>

#include <cstdint>

namespace miracle::gui {
namespace {

QColor fromRgb(std::uint32_t rgb) {
    return QColor(static_cast<int>((rgb >> 16) & 0xFF), static_cast<int>((rgb >> 8) & 0xFF),
                  static_cast<int>(rgb & 0xFF));
}

QFont defaultChatFont() {
    // A fixed-pitch face by default. IRC has always assumed one — ASCII art,
    // aligned columns and /me lines all depend on it — and the system's own
    // monospace choice is a better default than naming a family we hope
    // exists.
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSize(10);
    return font;
}

QFont mircFont() {
    // Fixedsys at 9pt — mIRC's own default. It ships with Windows and Wine and
    // is rarely on a Linux box, so a fixed-pitch fallback chain stands behind
    // it, and the TypeWriter hint makes even an unknown family resolve to a
    // monospace face rather than a proportional one.
    QFont font;
    font.setFamilies({QStringLiteral("Fixedsys"), QStringLiteral("Consolas"),
                      QStringLiteral("DejaVu Sans Mono"), QStringLiteral("monospace")});
    font.setStyleHint(QFont::TypeWriter);
    font.setFixedPitch(true);
    font.setPointSize(9);
    return font;
}

}  // namespace

const std::vector<Theme::ColorRole>& Theme::colorRoles() {
    // Ordered as a person would want to work through them: the two that set the
    // whole tone first, then the nick colours, then the event colours. The ids
    // are the struct's own field names, so a saved override reads as what it is.
    static const std::vector<ColorRole> roles = {
        {"background", "Background", &Theme::background},
        {"foreground", "Text", &Theme::foreground},
        {"dim", "Timestamp", &Theme::dim},
        {"selection", "Selection", &Theme::selection},
        {"selectionText", "Selected text", &Theme::selectionText},
        {"link", "Link", &Theme::link},
        {"ownNick", "Own nick", &Theme::ownNick},
        {"otherNick", "Other nick", &Theme::otherNick},
        {"nickOp", "Op (member list)", &Theme::nickOp},
        {"nickVoice", "Voice (member list)", &Theme::nickVoice},
        {"nickOper", "Owner/admin (member list)", &Theme::nickOper},
        {"activityMessage", "Activity: someone spoke", &Theme::activityMessage},
        {"activityEvent", "Activity: event", &Theme::activityEvent},
        {"activityHighlight", "Activity: your nick", &Theme::activityHighlight},
        {"join", "Join", &Theme::join},
        {"part", "Part / quit / kick", &Theme::part},
        {"notice", "Notice", &Theme::notice},
        {"error", "Error", &Theme::error},
        {"server", "Server / info", &Theme::server},
        {"action", "Action", &Theme::action},
        {"mode", "Mode / nick change", &Theme::mode},
    };
    return roles;
}

QColor Theme::nickColor(const QString& nick) const {
    if (nickPalette.isEmpty() || nick.isEmpty()) {
        return otherNick;
    }
    // A small stable hash over the case-folded nick, so the colour survives a
    // /nick that only changes case and does not depend on Qt's qHash seed.
    std::uint32_t hash = 2166136261U;  // FNV-1a
    for (const QChar ch : nick.toCaseFolded()) {
        hash = (hash ^ ch.unicode()) * 16777619U;
    }
    return nickPalette.at(static_cast<int>(hash % static_cast<std::uint32_t>(nickPalette.size())));
}

QColor Theme::resolve(const Color& color, bool isBackground) const {
    switch (color.kind) {
        case Color::Kind::Default:
            return isBackground ? background : foreground;
        case Color::Kind::Palette:
        case Color::Kind::Rgb:
            return fromRgb(color.resolve());
    }
    return isBackground ? background : foreground;
}

QColor Theme::colorFor(LineKind kind) const {
    switch (kind) {
        case LineKind::Message:
        case LineKind::OwnMessage:
            return foreground;
        case LineKind::Action:      return action;
        case LineKind::Notice:      return notice;
        case LineKind::Join:        return join;
        case LineKind::Part:
        case LineKind::Quit:
        case LineKind::Kick:        return part;
        case LineKind::NickChange:  return mode;
        case LineKind::Mode:        return mode;
        case LineKind::Topic:       return server;
        case LineKind::Server:      return server;
        case LineKind::Error:       return error;
        case LineKind::Raw:         return dim;
    }
    return foreground;
}

Theme Theme::dark() {
    Theme theme;
    theme.background = QColor(0x14, 0x18, 0x1A);
    theme.foreground = QColor(0xDD, 0xE4, 0xE7);
    theme.dim = QColor(0x6E, 0x7D, 0x84);
    theme.selection = QColor(0x1E, 0x4E, 0x4E);
    theme.selectionText = QColor(0xF0, 0xFA, 0xFA);
    theme.link = QColor(0x53, 0xC7, 0xC4);
    theme.ownNick = QColor(0x7A, 0xD1, 0x8F);
    theme.otherNick = QColor(0x8F, 0xB8, 0xE8);
    theme.nickOp     = QColor(0x7A, 0xD1, 0x8F);  // op: the green of ownNick
    theme.nickVoice  = QColor(0x8F, 0xB8, 0xE8);  // voice: a soft blue
    theme.nickOper   = QColor(0xC0, 0x94, 0xD8);  // owner/admin: purple
    // The server list's three activity marks: red for talk, blue for events,
    // orange for your own nick. Chosen to carry on this ground without
    // shouting louder than the text they sit beside.
    theme.activityMessage   = QColor(0xE0, 0x6C, 0x6C);
    theme.activityEvent     = QColor(0x6C, 0xA8, 0xE0);
    theme.activityHighlight = QColor(0xE8, 0xA3, 0x3D);
    theme.join = QColor(0x62, 0xA8, 0x76);
    theme.part = QColor(0xC0, 0x7A, 0x7A);
    theme.notice = QColor(0xD8, 0xB0, 0x6A);
    theme.error = QColor(0xE0, 0x76, 0x74);
    theme.server = QColor(0x86, 0x95, 0x9B);
    theme.action = QColor(0xC0, 0x94, 0xD8);
    theme.mode = QColor(0x9A, 0xA8, 0xAE);
    theme.font = defaultChatFont();
    return theme;
}

Theme Theme::light() {
    Theme theme;
    theme.background = QColor(0xFF, 0xFF, 0xFF);
    theme.foreground = QColor(0x16, 0x1A, 0x1C);
    theme.dim = QColor(0x80, 0x8D, 0x93);
    theme.selection = QColor(0xC8, 0xE6, 0xE5);
    theme.selectionText = QColor(0x0B, 0x1F, 0x1F);
    theme.link = QColor(0x00, 0x6E, 0x6D);
    theme.ownNick = QColor(0x1B, 0x74, 0x3A);
    theme.otherNick = QColor(0x1E, 0x5C, 0x99);
    theme.nickOp     = QColor(0x1B, 0x74, 0x3A);  // op: green
    theme.nickVoice  = QColor(0x1E, 0x5C, 0x99);  // voice: blue
    theme.nickOper   = QColor(0x7B, 0x3F, 0x9E);  // owner/admin: purple
    theme.activityMessage   = QColor(0xC0, 0x39, 0x2B);
    theme.activityEvent     = QColor(0x1F, 0x6F, 0xB2);
    theme.activityHighlight = QColor(0xC8, 0x7A, 0x1E);
    theme.join = QColor(0x1F, 0x7A, 0x3D);
    theme.part = QColor(0xA6, 0x33, 0x33);
    theme.notice = QColor(0x8A, 0x54, 0x00);
    theme.error = QColor(0xA6, 0x22, 0x22);
    theme.server = QColor(0x55, 0x63, 0x69);
    theme.action = QColor(0x7B, 0x3F, 0x9E);
    theme.mode = QColor(0x50, 0x5E, 0x64);
    theme.font = defaultChatFont();
    return theme;
}

Theme Theme::mirc() {
    // Measured, not guessed. The values come from a running mIRC with its
    // Colors dialog open: the swatch grid was sampled first and matched the
    // palette in format.h byte for byte, so what follows is a mapping onto
    // the sixteen we already have rather than a set of new colours.
    //
    // The labels in that dialog are drawn in the colour they name, but they
    // are small text under subpixel antialiasing, so no single pixel holds
    // the true colour. Each label was instead fitted against the palette
    // under the model that antialiasing places every pixel on the line from
    // the background to the real colour. Reading the scrollback of a live
    // channel, which renders without subpixel fringing, confirmed the fit.
    //
    // Where mIRC draws a distinction this struct does not, the note says so.
    Theme theme;

    theme.background = QColor(0xFF, 0xFF, 0xFF);  // white; so are the tree and nick list
    theme.foreground = QColor(0x00, 0x00, 0x00);  // Normal
    theme.dim        = QColor(0x7F, 0x7F, 0x7F);  // Gray
    theme.selection  = QColor(0xD1, 0xD1, 0xD1);  // sampled off the selected tree row
    theme.selectionText = QColor(0x2E, 0x2E, 0x2E);
    theme.ownNick    = QColor(0x00, 0x00, 0x00);  // Own
    // Black, as mIRC draws the nick in a message: the classic scheme does not
    // colour who is speaking. (The member list still colours by rank — that
    // is a deliberate departure, in nickOp/nickVoice/nickOper below.)
    theme.otherNick  = QColor(0x00, 0x00, 0x00);
    theme.nickOp     = QColor(0x00, 0x93, 0x00);  // op: green
    theme.nickVoice  = QColor(0x00, 0x00, 0x7F);  // voice: navy
    theme.nickOper   = QColor(0x9C, 0x00, 0x9C);  // owner/admin: purple
    // From mIRC's own sixteen, like the rest of this theme: maroon, navy and
    // orange, which read on white without the bright red's glare.
    theme.activityMessage   = QColor(0x7F, 0x00, 0x00);
    theme.activityEvent     = QColor(0x00, 0x00, 0x7F);
    theme.activityHighlight = QColor(0xFC, 0x7F, 0x00);
    theme.join       = QColor(0x00, 0x93, 0x00);  // Join
    theme.notice     = QColor(0x7F, 0x00, 0x00);  // Notice
    theme.action     = QColor(0x9C, 0x00, 0x9C);  // Action
    theme.mode       = QColor(0x00, 0x93, 0x00);  // Mode

    // Part, Quit and Kick share one field here. mIRC parts and kicks in
    // green but quits in blue, and green is the one that covers two of the
    // three.
    theme.part       = QColor(0x00, 0x93, 0x00);

    // Topic and server chatter share this one. mIRC draws topics in green
    // and Info in blue; blue wins because numerics are the bulk of what
    // lands here.
    theme.server     = QColor(0x00, 0x00, 0x7F);  // Info

    // Neither of these is a function mIRC names. A link is underlined in the
    // surrounding colour there, and errors arrive as ordinary server text —
    // so these two are the theme's own choice, picked from the same sixteen
    // to keep the palette closed.
    theme.link       = QColor(0x00, 0x00, 0x7F);
    theme.error      = QColor(0xFF, 0x00, 0x00);

    theme.font = mircFont();  // Fixedsys 9, mIRC's own default
    return theme;
}

Theme Theme::northern() {
    // Sampled from the NorthernIRC web client (irc.thern.io): a dark navy
    // ground with light blue-white text. Ops wear a gold '@' and voice a green
    // '+', and each nick carries its own colour out of a bright blue/pink/
    // purple set — so a conversation is a scatter of stable per-person colours
    // rather than one flat nick colour.
    Theme theme;
    theme.background = QColor(0x1A, 0x2A, 0x40);  // dark navy chat ground
    theme.foreground = QColor(0xD8, 0xE2, 0xEC);  // light blue-white text
    theme.dim        = QColor(0x6B, 0x7A, 0x90);  // muted steel blue: timestamps
    theme.selection  = QColor(0x2A, 0x4F, 0x76);  // the lit active-row blue
    theme.selectionText = QColor(0xF3, 0xF8, 0xFF);
    theme.link       = QColor(0x60, 0xBA, 0xF0);  // the accent/Send blue
    theme.ownNick    = QColor(0xD8, 0xE2, 0xEC);  // per-nick hashing overrides this
    theme.otherNick  = QColor(0xD8, 0xE2, 0xEC);
    theme.nickOp     = QColor(0xF5, 0xC5, 0x42);  // gold: the @ of an op
    theme.nickVoice  = QColor(0x6C, 0xB8, 0x7A);  // green: the + of voice
    theme.nickOper   = QColor(0xB6, 0x8C, 0xF0);  // purple: owner/admin
    theme.activityMessage   = QColor(0xF7, 0x6E, 0x6E);  // soft red: someone spoke
    theme.activityEvent     = QColor(0x60, 0xBA, 0xF0);  // accent blue: an event
    theme.activityHighlight = QColor(0xF0, 0x91, 0x3D);  // orange: your nick
    theme.join       = QColor(0x57, 0x97, 0x6B);  // green
    theme.part       = QColor(0xC0, 0x6E, 0x7A);  // muted red
    theme.notice     = QColor(0xF5, 0xC5, 0x42);  // gold
    theme.error      = QColor(0xF7, 0x6E, 0x6E);  // soft red
    theme.server     = QColor(0x8F, 0xA8, 0xC8);  // steel blue: numerics/info
    theme.action     = QColor(0xC6, 0x78, 0xDD);  // purple
    theme.mode       = QColor(0x8F, 0xA8, 0xC8);  // steel blue
    // The per-nick set: the four sampled from NorthernIRC plus a few more in
    // the same key, all legible on the navy ground.
    theme.nickPalette = {
        QColor(0x7A, 0xA2, 0xF7),  // blue (zerolux)
        QColor(0xC6, 0x78, 0xDD),  // purple (santo)
        QColor(0xFF, 0x79, 0xC6),  // pink (art0ne)
        QColor(0xF7, 0x8F, 0xB3),  // rose (ramses)
        QColor(0x56, 0xC7, 0xB0),  // teal
        QColor(0x98, 0xC3, 0x79),  // green
        QColor(0xE5, 0xC0, 0x7B),  // amber
        QColor(0x61, 0xAF, 0xEF),  // sky blue
        QColor(0xBB, 0x9A, 0xF7),  // lavender
        QColor(0xE0, 0x6C, 0x9F),  // magenta
    };
    theme.font = defaultChatFont();
    return theme;
}

Theme Theme::transparent() {
    // Glass over the desktop. The ground is a near-black smoke that only
    // tints what is behind it, so the text has to carry on its own: brighter
    // and more saturated than in Dark, because a light wallpaper may sit
    // straight under a line. Each nick keeps a colour of its own, as in
    // NorthernIRC, picked from the bright end so none of them sinks into a
    // busy background.
    Theme theme;
    theme.background = QColor(0x0A, 0x0E, 0x16);  // smoke; drawn at most 55% solid
    theme.foreground = QColor(0xF4, 0xF7, 0xFC);  // near-white text
    theme.dim        = QColor(0x9A, 0xA8, 0xBE);  // timestamps, still legible over glass
    theme.selection  = QColor(0x2E, 0x6C, 0xC8);
    theme.selectionText = QColor(0xFF, 0xFF, 0xFF);
    theme.link       = QColor(0x6F, 0xD8, 0xFF);  // ice blue
    theme.ownNick    = QColor(0xF4, 0xF7, 0xFC);  // per-nick hashing overrides this
    theme.otherNick  = QColor(0xF4, 0xF7, 0xFC);
    theme.nickOp     = QColor(0xFF, 0xD1, 0x4F);  // gold
    theme.nickVoice  = QColor(0x7D, 0xE8, 0x9B);  // mint
    theme.nickOper   = QColor(0xD1, 0x9C, 0xFF);  // violet
    theme.activityMessage   = QColor(0xFF, 0x7A, 0x7A);
    theme.activityEvent     = QColor(0x6F, 0xD8, 0xFF);
    theme.activityHighlight = QColor(0xFF, 0xA9, 0x4D);
    theme.join       = QColor(0x7D, 0xE8, 0x9B);  // mint
    theme.part       = QColor(0xFF, 0x8F, 0x9C);  // coral
    theme.notice     = QColor(0xFF, 0xD1, 0x4F);  // gold
    theme.error      = QColor(0xFF, 0x7A, 0x7A);
    theme.server     = QColor(0xA8, 0xC4, 0xE8);  // pale steel
    theme.action     = QColor(0xE0, 0x9C, 0xFF);  // violet
    theme.mode       = QColor(0xA8, 0xC4, 0xE8);
    theme.nickPalette = {
        QColor(0x8C, 0xB4, 0xFF),  // cornflower
        QColor(0xE0, 0x9C, 0xFF),  // violet
        QColor(0xFF, 0x8F, 0xD0),  // pink
        QColor(0xFF, 0xA9, 0x4D),  // orange
        QColor(0x5C, 0xE6, 0xC8),  // aqua
        QColor(0xB4, 0xE8, 0x6E),  // lime
        QColor(0xFF, 0xD1, 0x4F),  // gold
        QColor(0x6F, 0xD8, 0xFF),  // ice
        QColor(0xFF, 0x8F, 0x9C),  // coral
        QColor(0xC8, 0xB4, 0xFF),  // lavender
    };
    theme.maxOpacity = 55;
    theme.font = defaultChatFont();
    return theme;
}

}  // namespace miracle::gui
