// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace miracle {

/// The mIRC formatting control codes, as they appear on the wire.
namespace ctrl {
inline constexpr char kBold = '\x02';
inline constexpr char kColor = '\x03';
inline constexpr char kHexColor = '\x04';
inline constexpr char kReset = '\x0F';
inline constexpr char kMonospace = '\x11';
inline constexpr char kReverse = '\x16';
inline constexpr char kItalic = '\x1D';
inline constexpr char kStrikethrough = '\x1E';
inline constexpr char kUnderline = '\x1F';
}  // namespace ctrl

/// Number of entries in the mIRC palette. Index 99 means "default", so the
/// addressable range is 0–98.
inline constexpr int kPaletteSize = 99;

/// The palette as 0xRRGGBB. Out-of-range indices return 0 — check with
/// isPaletteIndex() first, or use a Color, which models absence properly.
///
/// These values are a de-facto interoperability standard: HexChat, Irssi and
/// WeeChat all render the same indices the same way. Matching them is what
/// makes coloured text from other clients look right, so the table is
/// protocol data rather than a theme decision.
[[nodiscard]] std::uint32_t paletteColor(int index) noexcept;

[[nodiscard]] bool isPaletteIndex(int index) noexcept;

/// A foreground or background colour, which may be unset.
struct Color {
    enum class Kind : std::uint8_t {
        Default,  ///< Use the theme's colour.
        Palette,  ///< One of the 99 indices.
        Rgb,      ///< A literal colour, from the \x04 hex extension.
    };

    Kind kind = Kind::Default;
    int index = 0;          ///< Meaningful when kind == Palette.
    std::uint32_t rgb = 0;  ///< 0xRRGGBB, meaningful when kind == Rgb.

    [[nodiscard]] bool isDefault() const noexcept { return kind == Kind::Default; }

    /// The colour as 0xRRGGBB, resolving a palette index. Callers must handle
    /// Default themselves, since only the theme knows what it means.
    [[nodiscard]] std::uint32_t resolve() const noexcept;

    [[nodiscard]] bool operator==(const Color& other) const noexcept {
        if (kind != other.kind) {
            return false;
        }
        switch (kind) {
            case Kind::Default: return true;
            case Kind::Palette: return index == other.index;
            case Kind::Rgb: return rgb == other.rgb;
        }
        return false;
    }
};

struct TextStyle {
    Color foreground;
    Color background;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strikethrough = false;
    bool monospace = false;
    /// Swap foreground and background at paint time. Kept as a flag rather
    /// than applied here because "default on default" only resolves once the
    /// theme is known.
    bool reverse = false;

    [[nodiscard]] bool operator==(const TextStyle& other) const noexcept {
        return foreground == other.foreground && background == other.background &&
               bold == other.bold && italic == other.italic && underline == other.underline &&
               strikethrough == other.strikethrough && monospace == other.monospace &&
               reverse == other.reverse;
    }
};

/// A span of text sharing one style. Offsets index into FormattedText::text.
struct StyledRun {
    std::size_t begin = 0;
    std::size_t length = 0;
    TextStyle style;
};

/// Text with its control codes removed, plus the styling they described.
///
/// The runs are contiguous and together cover the whole of `text`, with no
/// gaps and no overlaps, so a renderer can walk them in order and never has
/// to ask what style applies to a byte between two runs. Adjacent runs with
/// identical styles are merged.
struct FormattedText {
    std::string text;
    std::vector<StyledRun> runs;

    [[nodiscard]] bool empty() const noexcept { return text.empty(); }
};

/// Splits `raw` into styled runs, removing the control codes.
///
/// Malformed sequences are treated as literal text rather than dropped: a
/// stray \x03 with no digits resets the colours, and a comma that is not
/// followed by a digit is a comma. Users type these by accident constantly,
/// and eating their text would be worse than showing it.
[[nodiscard]] FormattedText parseFormatting(std::string_view raw);

/// The text with all formatting removed. Equivalent to
/// parseFormatting(raw).text, without building the runs.
[[nodiscard]] std::string stripFormatting(std::string_view raw);

/// Renders styling back to wire form. Used when sending text the user
/// composed with Ctrl+K and friends.
[[nodiscard]] std::string applyFormatting(const FormattedText& formatted);

}  // namespace miracle
