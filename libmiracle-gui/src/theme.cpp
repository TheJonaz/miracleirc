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
    // Neon blue and bright white, in the airier key of TabDesk: the ground is
    // a lifted navy — deep enough that the accents still read as lit, but well
    // clear of the near-black it used to be — and the blues are lighter and
    // more luminous. The neon comes from the saturated accents on the dark
    // ground, not from a bloom: a per-glyph glow redrew the text and fuzzed it,
    // so it is off (theme.glow) in favour of crisp, readable text. The accents
    // are rationed: cyan for links and your own voice, a light sky blue for
    // other people, a single violet for the things that should jump (actions,
    // operators), and warm amber and pink kept for notices and errors so an
    // alarm still stands out of the wash of blue.
    Theme theme;
    theme.background = QColor(0x1C, 0x30, 0x52);  // lifted navy — lighter, bluer
    theme.foreground = QColor(0xEA, 0xF2, 0xFF);  // bright airy white-blue
    theme.dim        = QColor(0x8B, 0xA2, 0xC8);  // light steel blue: timestamps
    theme.selection  = QColor(0x2C, 0x53, 0x8C);  // a lit navy block
    theme.selectionText = QColor(0xF3, 0xF8, 0xFF);
    theme.link       = QColor(0x5A, 0xD8, 0xFF);  // light cyan
    theme.ownNick    = QColor(0x5C, 0xE2, 0xFF);  // light cyan: you
    theme.otherNick  = QColor(0x8B, 0xBE, 0xFF);  // light sky blue: others
    theme.nickOp     = QColor(0x53, 0xE8, 0xC8);  // light teal: op
    theme.nickVoice  = QColor(0xA6, 0xC8, 0xFF);  // pale blue: voice
    theme.nickOper   = QColor(0xC4, 0x92, 0xFF);  // light violet: owner/admin
    theme.join       = QColor(0x5E, 0xE8, 0xB4);  // light mint
    theme.part       = QColor(0xFF, 0x93, 0xAB);  // light rose
    theme.notice     = QColor(0xFF, 0xD1, 0x76);  // light amber
    theme.error      = QColor(0xFF, 0x72, 0x8B);  // light hot pink
    theme.server     = QColor(0xAC, 0xC8, 0xF0);  // light steel blue: numerics
    theme.action     = QColor(0xC4, 0x92, 0xFF);  // light violet: /me
    theme.mode       = QColor(0x96, 0xE6, 0xFF);  // light cyan: mode changes
    theme.font = defaultChatFont();
    theme.glow = false;  // crisp text; the neon reads from the colours, not a bloom
    return theme;
}

}  // namespace miracle::gui
