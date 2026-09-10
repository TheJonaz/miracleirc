// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/theme.h"

#include <QFontDatabase>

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

Theme Theme::neon() {
    // Neon blue and bright white. The ground is a deep midnight navy — dark
    // enough that saturated accents read as glowing rather than merely
    // coloured — and what you read is crisp cool white. The glow is rationed:
    // electric cyan for links and your own voice, blue for other people, and
    // a single violet for the things that should jump (actions, operators),
    // with warm amber and hot pink kept for notices and errors so the eye can
    // still tell an alarm from the wash of blue.
    Theme theme;
    theme.background = QColor(0x0A, 0x0F, 0x1E);  // deep midnight navy
    theme.foreground = QColor(0xF1, 0xF7, 0xFF);  // bright cool white
    theme.dim        = QColor(0x5C, 0x6E, 0x93);  // steel blue: timestamps
    theme.selection  = QColor(0x12, 0x3A, 0x63);  // deep neon-blue block
    theme.selectionText = QColor(0xEA, 0xF6, 0xFF);
    theme.link       = QColor(0x29, 0xE6, 0xFF);  // neon cyan
    theme.ownNick    = QColor(0x3A, 0xE0, 0xFF);  // neon cyan: you
    theme.otherNick  = QColor(0x63, 0xA9, 0xFF);  // electric blue: others
    theme.nickOp     = QColor(0x2E, 0xE8, 0xC4);  // neon teal: op
    theme.nickVoice  = QColor(0x7F, 0xB2, 0xFF);  // soft neon blue: voice
    theme.nickOper   = QColor(0xB3, 0x6B, 0xFF);  // neon violet: owner/admin
    theme.join       = QColor(0x2F, 0xE8, 0xA6);  // neon mint
    theme.part       = QColor(0xE7, 0x73, 0x89);  // soft neon rose
    theme.notice     = QColor(0xFF, 0xC2, 0x4B);  // neon amber
    theme.error      = QColor(0xFF, 0x3D, 0x63);  // hot neon pink-red
    theme.server     = QColor(0x8F, 0xB6, 0xE8);  // cool steel blue: numerics
    theme.action     = QColor(0xB3, 0x6B, 0xFF);  // neon violet: /me
    theme.mode       = QColor(0x79, 0xE2, 0xFF);  // bright cyan: mode changes
    theme.font = defaultChatFont();
    return theme;
}

}  // namespace miracle::gui
