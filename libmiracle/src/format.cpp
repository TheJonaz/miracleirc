// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/format.h"

namespace miracle {
namespace {

/// Palette index 99 is the protocol's way of spelling "whatever the theme
/// uses", so it maps onto Color::Kind::Default and never onto an entry.
constexpr int kDefaultIndex = 99;
constexpr std::size_t kMaxIndexDigits = 2;
constexpr std::size_t kRgbDigits = 6;

bool isDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

/// The value of a hex digit, or -1 when `c` is not one.
int hexValue(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/// Anything the palette cannot address — 99, and any index a hand-built Color
/// might be carrying — is the default colour rather than a bogus entry.
Color paletteColorAt(int index) noexcept {
    Color color;
    if (index != kDefaultIndex && isPaletteIndex(index)) {
        color.kind = Color::Kind::Palette;
        color.index = index;
    }
    return color;
}

Color rgbColor(std::uint32_t rgb) noexcept {
    Color color;
    color.kind = Color::Kind::Rgb;
    color.rgb = rgb;
    return color;
}

/// Consumes up to two decimal digits at `pos`. Returns -1, having moved
/// nothing, when there is not even one — which is how the caller tells a
/// colour code apart from a colour reset.
int takeIndex(std::string_view raw, std::size_t& pos) noexcept {
    int value = -1;
    for (std::size_t n = 0; n < kMaxIndexDigits && pos < raw.size() && isDigit(raw[pos]);
         ++n, ++pos) {
        value = (value < 0 ? 0 : value * 10) + (raw[pos] - '0');
    }
    return value;
}

/// Consumes exactly six hex digits at `pos`. Anything shorter leaves `pos`
/// where it was, so the caller can hand the characters back as literal text.
bool takeRgb(std::string_view raw, std::size_t& pos, std::uint32_t& out) noexcept {
    if (raw.size() - pos < kRgbDigits) {
        return false;
    }
    std::uint32_t value = 0;
    for (std::size_t n = 0; n < kRgbDigits; ++n) {
        const int digit = hexValue(raw[pos + n]);
        if (digit < 0) {
            return false;
        }
        value = value * 16 + static_cast<std::uint32_t>(digit);
    }
    pos += kRgbDigits;
    out = value;
    return true;
}

/// Applies a \x03 sequence, consuming only the characters that belong to it.
void applyPaletteCode(std::string_view raw, std::size_t& pos, TextStyle& style) noexcept {
    const int foreground = takeIndex(raw, pos);
    if (foreground < 0) {
        // No digits at all: a bare \x03 clears both colours and nothing else.
        // It must not eat a following comma either, because with no foreground
        // there is nothing for a background to hang off.
        style.foreground = Color{};
        style.background = Color{};
        return;
    }
    // A foreground on its own leaves the background alone, which is what every
    // other client does and what people rely on when recolouring mid-line.
    style.foreground = paletteColorAt(foreground);

    // The comma is part of the code only when a digit follows it. Otherwise
    // the user typed a comma and expects to read one back.
    if (pos + 1 < raw.size() && raw[pos] == ',' && isDigit(raw[pos + 1])) {
        ++pos;
        style.background = paletteColorAt(takeIndex(raw, pos));
    }
}

/// Applies a \x04 sequence. Six hex digits or nothing: a short or malformed
/// run of characters is left in the text rather than silently swallowed.
void applyRgbCode(std::string_view raw, std::size_t& pos, TextStyle& style) noexcept {
    std::uint32_t foreground = 0;
    if (!takeRgb(raw, pos, foreground)) {
        style.foreground = Color{};
        style.background = Color{};
        return;
    }
    style.foreground = rgbColor(foreground);

    if (pos < raw.size() && raw[pos] == ',') {
        std::size_t afterComma = pos + 1;
        std::uint32_t background = 0;
        if (takeRgb(raw, afterComma, background)) {
            pos = afterComma;
            style.background = rgbColor(background);
        }
    }
}

/// The one scanner behind both parseFormatting() and stripFormatting().
///
/// How much of a control sequence gets consumed never depends on the style
/// accumulated so far, so the run bookkeeping can be switched off for callers
/// that only want the text.
FormattedText scan(std::string_view raw, bool wantRuns) {
    FormattedText out;
    out.text.reserve(raw.size());

    TextStyle style;
    const auto emit = [&](char byte) {
        if (wantRuns) {
            // A run starts only where the style genuinely differs, which is
            // both what merges equal neighbours and what stops zero-length
            // runs from ever being created.
            if (out.runs.empty() || !(out.runs.back().style == style)) {
                out.runs.push_back(StyledRun{out.text.size(), 0, style});
            }
            ++out.runs.back().length;
        }
        out.text.push_back(byte);
    };

    for (std::size_t pos = 0; pos < raw.size();) {
        const char c = raw[pos];
        switch (c) {
            case ctrl::kBold: style.bold = !style.bold; ++pos; break;
            case ctrl::kItalic: style.italic = !style.italic; ++pos; break;
            case ctrl::kUnderline: style.underline = !style.underline; ++pos; break;
            case ctrl::kStrikethrough:
                style.strikethrough = !style.strikethrough;
                ++pos;
                break;
            case ctrl::kMonospace: style.monospace = !style.monospace; ++pos; break;
            case ctrl::kReverse: style.reverse = !style.reverse; ++pos; break;
            case ctrl::kReset: style = TextStyle{}; ++pos; break;
            case ctrl::kColor: ++pos; applyPaletteCode(raw, pos, style); break;
            case ctrl::kHexColor: ++pos; applyRgbCode(raw, pos, style); break;
            default: emit(c); ++pos; break;
        }
    }
    return out;
}

// --- rendering back to the wire -------------------------------------------

void appendIndex(std::string& out, int index) {
    out.push_back(static_cast<char>('0' + index / 10));
    out.push_back(static_cast<char>('0' + index % 10));
}

void appendRgb(std::string& out, std::uint32_t rgb) {
    static constexpr char kHexAlphabet[] = "0123456789ABCDEF";
    for (int shift = 20; shift >= 0; shift -= 4) {
        out.push_back(kHexAlphabet[(rgb >> shift) & 0xFu]);
    }
}

int paletteIndexOf(const Color& color) noexcept {
    return (color.kind == Color::Kind::Palette && isPaletteIndex(color.index))
               ? color.index
               : kDefaultIndex;
}

/// Writes the codes that take a default style to `style`.
///
/// Returns true when the last code written would still swallow a comma as a
/// background introducer, which the caller has to break up if the text it is
/// about to append starts with one.
bool appendStyle(std::string& out, const TextStyle& style) {
    const bool fgRgb = style.foreground.kind == Color::Kind::Rgb;
    const bool bgRgb = style.background.kind == Color::Kind::Rgb;
    bool commaAtRisk = false;

    if (bgRgb) {
        // \x04 is the only code that can set an RGB background, and it always
        // sets a foreground too, so an unwanted one is written and then
        // overridden — \x03 with a foreground alone leaves the background.
        out.push_back(ctrl::kHexColor);
        appendRgb(out, style.foreground.resolve());
        out.push_back(',');
        appendRgb(out, style.background.rgb);
        if (!fgRgb) {
            out.push_back(ctrl::kColor);
            appendIndex(out, paletteIndexOf(style.foreground));
            commaAtRisk = true;
        }
    } else if (fgRgb) {
        if (!style.background.isDefault()) {
            // Palette background first, for the same reason in reverse: the
            // \x04 below touches only the foreground, so this survives it.
            out.push_back(ctrl::kColor);
            appendIndex(out, kDefaultIndex);
            out.push_back(',');
            appendIndex(out, paletteIndexOf(style.background));
        }
        out.push_back(ctrl::kHexColor);
        appendRgb(out, style.foreground.rgb);
        commaAtRisk = true;
    } else if (!style.foreground.isDefault() || !style.background.isDefault()) {
        // Both halves, always zero padded, so that neither a following digit
        // nor a following comma can be mistaken for part of the code.
        out.push_back(ctrl::kColor);
        appendIndex(out, paletteIndexOf(style.foreground));
        out.push_back(',');
        appendIndex(out, paletteIndexOf(style.background));
    }

    const std::size_t beforeFlags = out.size();
    if (style.bold) {
        out.push_back(ctrl::kBold);
    }
    if (style.italic) {
        out.push_back(ctrl::kItalic);
    }
    if (style.underline) {
        out.push_back(ctrl::kUnderline);
    }
    if (style.strikethrough) {
        out.push_back(ctrl::kStrikethrough);
    }
    if (style.monospace) {
        out.push_back(ctrl::kMonospace);
    }
    if (style.reverse) {
        out.push_back(ctrl::kReverse);
    }
    // A flag code consumes nothing after itself, so any of them doubles as the
    // separator the comma would otherwise need.
    return commaAtRisk && out.size() == beforeFlags;
}

}  // namespace

FormattedText parseFormatting(std::string_view raw) {
    return scan(raw, true);
}

std::string stripFormatting(std::string_view raw) {
    return scan(raw, false).text;
}

std::string applyFormatting(const FormattedText& formatted) {
    if (formatted.runs.empty()) {
        // Nothing describes the text, so the text is already its own wire form.
        return formatted.text;
    }

    std::string out;
    out.reserve(formatted.text.size() + formatted.runs.size() * 8);

    const std::string_view body(formatted.text);
    const TextStyle plain;
    bool stateIsDirty = false;

    for (const StyledRun& run : formatted.runs) {
        if (run.length == 0 || run.begin >= body.size()) {
            continue;
        }
        const std::string_view chunk = body.substr(run.begin, run.length);

        // Every run is rendered from a clean slate. Working out the minimal
        // set of toggles between two arbitrary styles buys a handful of bytes
        // and costs the one property that matters, which is being right.
        if (stateIsDirty) {
            out.push_back(ctrl::kReset);
        }
        if (appendStyle(out, run.style) && chunk.front() == ',') {
            // A bold toggle either side of nothing changes no styling, but it
            // does stop the comma being read as a background introducer.
            out.push_back(ctrl::kBold);
            out.push_back(ctrl::kBold);
        }
        out += chunk;
        stateIsDirty = !(run.style == plain);
    }
    return out;
}

}  // namespace miracle
