// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>

#include "mircale/format.h"

namespace mircale {
namespace {

/// The mIRC colour palette.
///
/// 0–15 are the original sixteen every IRC client has agreed on since the
/// nineties. 16–98 are the extended palette added later and adopted across
/// HexChat, Irssi and WeeChat; the layout is deliberate — 16–87 are six hue
/// ramps of twelve, and 88–98 are a greyscale wedge.
///
/// Index 99 means "default" and has no entry here.
constexpr std::array<std::uint32_t, kPaletteSize> kPalette = {
    // 0–15: the original sixteen.
    0xFFFFFF, 0x000000, 0x00007F, 0x009300, 0xFF0000, 0x7F0000, 0x9C009C, 0xFC7F00,
    0xFFFF00, 0x00FC00, 0x009393, 0x00FFFF, 0x0000FC, 0xFF00FF, 0x7F7F7F, 0xD2D2D2,
    // 16–27: darkest hue ramp.
    0x470000, 0x472100, 0x474700, 0x324700, 0x004700, 0x00472C, 0x004747, 0x002747,
    0x000047, 0x2E0047, 0x470047, 0x47002A,
    // 28–39.
    0x740000, 0x743A00, 0x747400, 0x517400, 0x007400, 0x007449, 0x007474, 0x004074,
    0x000074, 0x4B0074, 0x740074, 0x740045,
    // 40–51.
    0xB50000, 0xB56300, 0xB5B500, 0x7DB500, 0x00B500, 0x00B571, 0x00B5B5, 0x0063B5,
    0x0000B5, 0x7500B5, 0xB500B5, 0xB5006B,
    // 52–63: full saturation.
    0xFF0000, 0xFF8C00, 0xFFFF00, 0xB2FF00, 0x00FF00, 0x00FFA0, 0x00FFFF, 0x008CFF,
    0x0000FF, 0xA500FF, 0xFF00FF, 0xFF0098,
    // 64–75.
    0xFF5959, 0xFFB459, 0xFFFF71, 0xCFFF60, 0x6FFF6F, 0x65FFC9, 0x6DFFFF, 0x59B4FF,
    0x5959FF, 0xC459FF, 0xFF66FF, 0xFF59BC,
    // 76–87: palest hue ramp.
    0xFF9C9C, 0xFFD39C, 0xFFFF9C, 0xE2FF9C, 0x9CFF9C, 0x9CFFDB, 0x9CFFFF, 0x9CD3FF,
    0x9C9CFF, 0xDC9CFF, 0xFF9CFF, 0xFF94D3,
    // 88–98: greyscale.
    0x000000, 0x131313, 0x282828, 0x363636, 0x4D4D4D, 0x656565, 0x818181, 0x9F9F9F,
    0xBCBCBC, 0xE2E2E2, 0xFFFFFF,
};

static_assert(kPalette.size() == static_cast<std::size_t>(kPaletteSize),
              "palette table and kPaletteSize disagree");

}  // namespace

bool isPaletteIndex(int index) noexcept {
    return index >= 0 && index < kPaletteSize;
}

std::uint32_t paletteColor(int index) noexcept {
    return isPaletteIndex(index) ? kPalette[static_cast<std::size_t>(index)] : 0;
}

std::uint32_t Color::resolve() const noexcept {
    switch (kind) {
        case Kind::Rgb: return rgb;
        case Kind::Palette: return paletteColor(index);
        case Kind::Default: return 0;
    }
    return 0;
}

}  // namespace mircale
