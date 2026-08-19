// SPDX-License-Identifier: GPL-3.0-or-later

#include "mircale/gui/theme.h"

#include <QFontDatabase>

namespace mircale::gui {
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

}  // namespace mircale::gui
