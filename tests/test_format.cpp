// SPDX-License-Identifier: GPL-3.0-or-later

// mIRC formatting codes: the toggles, the two colour codes, and the pile of
// malformed shapes that real users type by accident every day.

#include <cstdint>
#include <string>
#include <string_view>

#include "miracle/format.h"
#include "support.h"

namespace testing {

inline std::string display(const miracle::Color& color) {
    switch (color.kind) {
        case miracle::Color::Kind::Default: return "default";
        case miracle::Color::Kind::Palette: return "palette:" + std::to_string(color.index);
        case miracle::Color::Kind::Rgb: return "rgb:" + std::to_string(color.rgb);
    }
    return "?";
}

inline std::string display(const miracle::TextStyle& style) {
    std::string out = "fg=" + display(style.foreground) + " bg=" + display(style.background);
    if (style.bold) {
        out += " bold";
    }
    if (style.italic) {
        out += " italic";
    }
    if (style.underline) {
        out += " underline";
    }
    if (style.strikethrough) {
        out += " strike";
    }
    if (style.monospace) {
        out += " mono";
    }
    if (style.reverse) {
        out += " reverse";
    }
    return out;
}

}  // namespace testing

namespace {

// The codes are named rather than written inline because a hex escape is
// greedy: "\x02" glued to "bold" compiles as the single character 0x2b, and
// "\x03" glued to "04" is a hex escape out of range. Naming them takes the
// trap out of every case below instead of relying on remembering to split the
// literal in exactly the right places.
const std::string kBold = "\x02";
const std::string kColor = "\x03";
const std::string kHexColor = "\x04";
const std::string kReset = "\x0F";
const std::string kMono = "\x11";
const std::string kReverse = "\x16";
const std::string kItalic = "\x1D";
const std::string kStrike = "\x1E";
const std::string kUnderline = "\x1F";

miracle::TextStyle plain() {
    return miracle::TextStyle{};
}

miracle::Color palette(int index) {
    miracle::Color color;
    color.kind = miracle::Color::Kind::Palette;
    color.index = index;
    return color;
}

miracle::Color rgb(std::uint32_t value) {
    miracle::Color color;
    color.kind = miracle::Color::Kind::Rgb;
    color.rgb = value;
    return color;
}

miracle::TextStyle coloured(miracle::Color foreground, miracle::Color background) {
    miracle::TextStyle style;
    style.foreground = foreground;
    style.background = background;
    return style;
}

bool isControlCode(char c) noexcept {
    return c == miracle::ctrl::kBold || c == miracle::ctrl::kColor ||
           c == miracle::ctrl::kHexColor || c == miracle::ctrl::kReset ||
           c == miracle::ctrl::kMonospace || c == miracle::ctrl::kReverse ||
           c == miracle::ctrl::kItalic || c == miracle::ctrl::kStrikethrough ||
           c == miracle::ctrl::kUnderline;
}

/// runs[index], or a placeholder if it is not there.
///
/// A case that indexes straight into the vector takes the whole suite down
/// with it the moment the parser stops producing the run it expected, and a
/// crash reports nothing. This reports the missing run and carries on.
const miracle::StyledRun& runAt(const miracle::FormattedText& formatted, std::size_t index) {
    static const miracle::StyledRun kMissing;
    if (index >= formatted.runs.size()) {
        CHECK(index < formatted.runs.size());
        return kMissing;
    }
    return formatted.runs[index];
}

/// Every guarantee format.h makes about a FormattedText it hands out.
///
/// This is checked on every parse in the suite rather than in one dedicated
/// case, because a renderer that walks the runs and trusts them will read past
/// the end of the text the moment one of these stops holding.
void checkInvariants(const miracle::FormattedText& formatted) {
    std::size_t at = 0;
    for (const miracle::StyledRun& run : formatted.runs) {
        CHECK_EQ(run.begin, at);
        CHECK(run.length > 0);
        at += run.length;
    }
    CHECK_EQ(at, formatted.text.size());
    CHECK_EQ(formatted.runs.empty(), formatted.text.empty());

    for (std::size_t i = 1; i < formatted.runs.size(); ++i) {
        CHECK(!(formatted.runs[i].style == formatted.runs[i - 1].style));
    }
    for (const char c : formatted.text) {
        CHECK(!isControlCode(c));
    }
}

/// Parses and asserts the invariants, plus the documented equivalence between
/// stripFormatting() and the text half of a parse.
miracle::FormattedText parsed(std::string_view raw) {
    miracle::FormattedText formatted = miracle::parseFormatting(raw);
    checkInvariants(formatted);
    CHECK_EQ(miracle::stripFormatting(raw), formatted.text);
    return formatted;
}

/// Rendering to the wire and reading it back must be the identity.
void checkRendersBack(const miracle::FormattedText& formatted) {
    const miracle::FormattedText again = parsed(miracle::applyFormatting(formatted));
    CHECK_EQ(again.text, formatted.text);
    CHECK_EQ(again.runs.size(), formatted.runs.size());
    if (again.runs.size() != formatted.runs.size()) {
        return;
    }
    for (std::size_t i = 0; i < formatted.runs.size(); ++i) {
        CHECK_EQ(again.runs[i].begin, formatted.runs[i].begin);
        CHECK_EQ(again.runs[i].length, formatted.runs[i].length);
        CHECK_EQ(again.runs[i].style, formatted.runs[i].style);
    }
}

void checkRoundTrip(std::string_view raw) {
    checkRendersBack(parsed(raw));
}

/// One run covering the whole of `text`, for the cases that are about what
/// applyFormatting() emits rather than about what the parser accepts.
miracle::FormattedText oneRun(std::string text, miracle::TextStyle style) {
    miracle::FormattedText formatted;
    formatted.text = std::move(text);
    formatted.runs.push_back(miracle::StyledRun{0, formatted.text.size(), style});
    return formatted;
}

}  // namespace

// --- the shape of the output ----------------------------------------------

TEST(empty_input_yields_nothing) {
    const auto formatted = parsed("");
    CHECK(formatted.text.empty());
    CHECK(formatted.runs.empty());
    CHECK(formatted.empty());
}

TEST(plain_text_is_a_single_default_run) {
    const auto formatted = parsed("hello world");
    CHECK_EQ(formatted.text, "hello world");
    CHECK_EQ(formatted.runs.size(), std::size_t{1});
    CHECK_EQ(runAt(formatted, 0).begin, std::size_t{0});
    CHECK_EQ(runAt(formatted, 0).length, std::size_t{11});
    CHECK_EQ(runAt(formatted, 0).style, plain());
}

TEST(codes_without_text_produce_no_runs) {
    // Runs describe bytes, and no byte was written — a zero-length run here
    // would break the "runs are never empty" half of the contract.
    const auto formatted = parsed(kBold + kItalic + kColor + "04" + kReset);
    CHECK(formatted.text.empty());
    CHECK(formatted.runs.empty());
}

TEST(adjacent_equal_styles_are_merged) {
    // Bold off then straight back on leaves the style where it started, so the
    // two sides must land in one run rather than two identical ones.
    const auto formatted = parsed("a" + kBold + kBold + "b");
    CHECK_EQ(formatted.text, "ab");
    CHECK_EQ(formatted.runs.size(), std::size_t{1});
    CHECK_EQ(runAt(formatted, 0).length, std::size_t{2});
}

TEST(redundant_reset_does_not_split_a_run) {
    const auto formatted = parsed("a" + kReset + "b");
    CHECK_EQ(formatted.text, "ab");
    CHECK_EQ(formatted.runs.size(), std::size_t{1});
}

TEST(control_codes_never_survive_into_the_text) {
    const auto formatted = parsed(kBold + kItalic + kUnderline + kStrike + kMono + kReverse +
                                  kColor + "04,08" + kHexColor + "FF0000,00FF00" + "text" +
                                  kReset + "more");
    CHECK_EQ(formatted.text, "textmore");
}

// --- the flag toggles ------------------------------------------------------

TEST(each_flag_has_its_own_code) {
    CHECK(runAt(parsed(kBold + "x"), 0).style.bold);
    CHECK(runAt(parsed(kItalic + "x"), 0).style.italic);
    CHECK(runAt(parsed(kUnderline + "x"), 0).style.underline);
    CHECK(runAt(parsed(kStrike + "x"), 0).style.strikethrough);
    CHECK(runAt(parsed(kMono + "x"), 0).style.monospace);
    CHECK(runAt(parsed(kReverse + "x"), 0).style.reverse);
}

TEST(a_flag_code_toggles_rather_than_sets) {
    const auto formatted = parsed("a" + kBold + "b" + kBold + "c");
    CHECK_EQ(formatted.text, "abc");
    CHECK_EQ(formatted.runs.size(), std::size_t{3});
    CHECK(!runAt(formatted, 0).style.bold);
    CHECK(runAt(formatted, 1).style.bold);
    CHECK(!runAt(formatted, 2).style.bold);
}

TEST(flags_are_independent_of_one_another) {
    const auto formatted = parsed(kBold + kItalic + "x");
    CHECK(runAt(formatted, 0).style.bold);
    CHECK(runAt(formatted, 0).style.italic);
    CHECK(!runAt(formatted, 0).style.underline);
    CHECK(!runAt(formatted, 0).style.reverse);
}

TEST(nested_toggles_overlap_rather_than_nest) {
    // <b>a<u>b</b>c</u>: the closing bold does not close the underline.
    const auto formatted = parsed(kBold + "a" + kUnderline + "b" + kBold + "c" + kUnderline);
    CHECK_EQ(formatted.text, "abc");
    CHECK_EQ(formatted.runs.size(), std::size_t{3});
    CHECK(runAt(formatted, 0).style.bold && !runAt(formatted, 0).style.underline);
    CHECK(runAt(formatted, 1).style.bold && runAt(formatted, 1).style.underline);
    CHECK(!runAt(formatted, 2).style.bold && runAt(formatted, 2).style.underline);
}

TEST(reset_clears_every_flag) {
    const auto formatted =
        parsed(kBold + kItalic + kUnderline + kStrike + kMono + kReverse + "a" + kReset + "b");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 1).style, plain());
}

TEST(reset_clears_the_colours_too) {
    const auto formatted = parsed(kColor + "04,08" + kBold + "a" + kReset + "b");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 1).style, plain());
}

// --- the palette colour code ----------------------------------------------

TEST(two_digit_foreground) {
    const auto formatted = parsed(kColor + "12text");
    CHECK_EQ(formatted.text, "text");
    CHECK_EQ(runAt(formatted, 0).style.foreground, palette(12));
    CHECK_EQ(runAt(formatted, 0).style.background, miracle::Color{});
}

TEST(one_digit_foreground_stops_at_the_first_non_digit) {
    const auto formatted = parsed(kColor + "1text");
    CHECK_EQ(formatted.text, "text");
    CHECK_EQ(runAt(formatted, 0).style.foreground, palette(1));
}

TEST(digits_are_consumed_greedily_up_to_two) {
    // "\x03123" is colour 12 followed by a literal 3, not colour 123 and not
    // colour 1 followed by "23". Getting this wrong mangles every line that
    // puts a number straight after a colour.
    const auto formatted = parsed(kColor + "123");
    CHECK_EQ(formatted.text, "3");
    CHECK_EQ(runAt(formatted, 0).style.foreground, palette(12));
}

TEST(foreground_and_background) {
    const auto formatted = parsed(kColor + "4,12text");
    CHECK_EQ(formatted.text, "text");
    CHECK_EQ(runAt(formatted, 0).style.foreground, palette(4));
    CHECK_EQ(runAt(formatted, 0).style.background, palette(12));
}

TEST(a_background_needs_a_foreground_first) {
    // With no foreground digits the code is a reset, so the comma cannot be
    // the introducer for anything and stays in the text along with its digits.
    const auto formatted = parsed(kColor + "04a" + kColor + ",4b");
    CHECK_EQ(formatted.text, "a,4b");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 0).style.foreground, palette(4));
    CHECK_EQ(runAt(formatted, 1).style, plain());
}

TEST(a_comma_with_no_digit_after_it_is_literal_text) {
    // The comma must not be consumed either: "\x034,text" shows ",text".
    const auto formatted = parsed(kColor + "4,text");
    CHECK_EQ(formatted.text, ",text");
    CHECK_EQ(formatted.runs.size(), std::size_t{1});
    CHECK_EQ(runAt(formatted, 0).style.foreground, palette(4));
    CHECK_EQ(runAt(formatted, 0).style.background, miracle::Color{});
}

TEST(a_trailing_comma_is_literal_text) {
    const auto formatted = parsed(kColor + "4,");
    CHECK_EQ(formatted.text, ",");
    CHECK_EQ(runAt(formatted, 0).style.foreground, palette(4));
}

TEST(a_bare_colour_code_resets_both_colours) {
    const auto formatted = parsed(kColor + "04,08a" + kColor + "b");
    CHECK_EQ(formatted.text, "ab");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 1).style.foreground, miracle::Color{});
    CHECK_EQ(runAt(formatted, 1).style.background, miracle::Color{});
}

TEST(a_bare_colour_code_leaves_the_flags_alone) {
    // It is a colour reset, not a \x0F — Ctrl+K then Enter should not also
    // turn the user's bold off.
    const auto formatted = parsed(kBold + kColor + "04a" + kColor + "b");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK(runAt(formatted, 1).style.bold);
    CHECK(runAt(formatted, 1).style.foreground.isDefault());
}

TEST(index_99_is_the_default_colour_not_a_palette_entry) {
    // kPaletteSize is 99, so palette index 99 is not addressable; treating it
    // as one would index off the end of the table.
    CHECK(!miracle::isPaletteIndex(99));
    const auto formatted = parsed(kColor + "04a" + kColor + "99b");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 1).style.foreground, miracle::Color{});
    CHECK(runAt(formatted, 1).style.foreground.kind == miracle::Color::Kind::Default);
}

TEST(background_99_is_the_default_colour) {
    const auto formatted = parsed(kColor + "04,08a" + kColor + "04,99b");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 1).style.foreground, palette(4));
    CHECK_EQ(runAt(formatted, 1).style.background, miracle::Color{});
}

TEST(index_98_is_the_last_addressable_entry) {
    CHECK(miracle::isPaletteIndex(98));
    const auto formatted = parsed(kColor + "98,00x");
    CHECK_EQ(runAt(formatted, 0).style.foreground, palette(98));
    CHECK_EQ(runAt(formatted, 0).style.background, palette(0));
}

TEST(a_foreground_alone_leaves_the_background) {
    // Judgement call, matching every other client: only a bare \x03 or a \x0F
    // clears a background, so recolouring the foreground mid-line keeps it.
    const auto formatted = parsed(kColor + "04,08a" + kColor + "12b");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 1).style.foreground, palette(12));
    CHECK_EQ(runAt(formatted, 1).style.background, palette(8));
}

TEST(a_colour_code_at_the_end_of_the_input) {
    const auto formatted = parsed(kColor + "04a" + kColor);
    CHECK_EQ(formatted.text, "a");
    CHECK_EQ(formatted.runs.size(), std::size_t{1});
    CHECK_EQ(runAt(formatted, 0).style.foreground, palette(4));
}

// --- the hex colour code ---------------------------------------------------

TEST(hex_foreground) {
    const auto formatted = parsed(kHexColor + "FF8800text");
    CHECK_EQ(formatted.text, "text");
    CHECK_EQ(runAt(formatted, 0).style.foreground, rgb(0xFF8800));
    CHECK_EQ(runAt(formatted, 0).style.background, miracle::Color{});
}

TEST(hex_foreground_and_background) {
    const auto formatted = parsed(kHexColor + "FF0000,00FF00text");
    CHECK_EQ(formatted.text, "text");
    CHECK_EQ(runAt(formatted, 0).style.foreground, rgb(0xFF0000));
    CHECK_EQ(runAt(formatted, 0).style.background, rgb(0x00FF00));
}

TEST(hex_digits_are_case_insensitive) {
    CHECK_EQ(runAt(parsed(kHexColor + "abcdefx"), 0).style.foreground, rgb(0xABCDEF));
    CHECK_EQ(runAt(parsed(kHexColor + "AbCdEfx"), 0).style.foreground, rgb(0xABCDEF));
}

TEST(hex_takes_exactly_six_digits) {
    // A seventh digit belongs to the text, the same way a third decimal digit
    // does for \x03.
    const auto formatted = parsed(kHexColor + "FF00007");
    CHECK_EQ(formatted.text, "7");
    CHECK_EQ(runAt(formatted, 0).style.foreground, rgb(0xFF0000));
}

TEST(a_short_hex_run_is_a_reset_and_stays_literal) {
    // Fewer than six digits: the \x04 is a colour reset and not one of the
    // characters after it is consumed, so the user still sees what they typed.
    const auto formatted = parsed(kColor + "04a" + kHexColor + "FF00 oops");
    CHECK_EQ(formatted.text, "aFF00 oops");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 0).style.foreground, palette(4));
    CHECK_EQ(runAt(formatted, 1).style, plain());
}

TEST(a_non_hex_character_within_the_six_makes_it_a_reset) {
    const auto formatted = parsed(kColor + "04,08a" + kHexColor + "FF00GG rest");
    CHECK_EQ(formatted.text, "aFF00GG rest");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 1).style, plain());
}

TEST(a_hex_reset_leaves_the_flags_alone) {
    const auto formatted = parsed(kBold + kColor + "04a" + kHexColor + "zz");
    CHECK_EQ(formatted.text, "azz");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK(runAt(formatted, 1).style.bold);
    CHECK(runAt(formatted, 1).style.foreground.isDefault());
}

TEST(a_hex_background_needs_all_six_digits) {
    // Short of six the comma belongs to the text, exactly as for \x03.
    const auto formatted = parsed(kHexColor + "FF0000,ABC");
    CHECK_EQ(formatted.text, ",ABC");
    CHECK_EQ(runAt(formatted, 0).style.foreground, rgb(0xFF0000));
    CHECK_EQ(runAt(formatted, 0).style.background, miracle::Color{});
}

TEST(a_hex_background_comma_with_no_digits_is_literal) {
    const auto formatted = parsed(kHexColor + "FF0000,");
    CHECK_EQ(formatted.text, ",");
    CHECK_EQ(runAt(formatted, 0).style.foreground, rgb(0xFF0000));
}

TEST(a_hex_code_at_the_end_of_the_input) {
    const auto formatted = parsed("text" + kHexColor);
    CHECK_EQ(formatted.text, "text");
    CHECK_EQ(formatted.runs.size(), std::size_t{1});
    CHECK_EQ(runAt(formatted, 0).style, plain());
}

TEST(hex_and_palette_colours_mix_on_one_style) {
    const auto formatted = parsed(kColor + "99,03" + kHexColor + "FF8800x");
    CHECK_EQ(formatted.text, "x");
    CHECK_EQ(runAt(formatted, 0).style.foreground, rgb(0xFF8800));
    CHECK_EQ(runAt(formatted, 0).style.background, palette(3));
}

// --- UTF-8 -----------------------------------------------------------------

TEST(utf8_passes_through_untouched) {
    const auto formatted = parsed(kBold + "héllo wörld" + kReset + " 日本語");
    CHECK_EQ(formatted.text, "héllo wörld 日本語");
}

TEST(run_offsets_are_byte_offsets) {
    // "héllo" is six bytes, not five: a renderer slicing the text by these
    // offsets would cut a codepoint in half if they were counted otherwise.
    const auto formatted = parsed(kBold + "héllo" + kReset + "日本語");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 0).length, std::size_t{6});
    CHECK_EQ(runAt(formatted, 1).begin, std::size_t{6});
    CHECK_EQ(runAt(formatted, 1).length, std::size_t{9});
    CHECK_EQ(formatted.text.size(), std::size_t{15});
}

TEST(a_code_may_sit_between_two_codepoints) {
    const auto formatted = parsed("é" + kBold + "é");
    CHECK_EQ(formatted.text, "éé");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 0).length, std::size_t{2});
    CHECK_EQ(runAt(formatted, 1).begin, std::size_t{2});
}

// --- stripFormatting -------------------------------------------------------

TEST(strip_formatting_removes_every_code) {
    const std::string raw = kColor + "04,08WARNING" + kReset + " " + kBold + kUnderline +
                            "read this" + kUnderline + kBold + " " + kHexColor +
                            "FF0000,00FF00now" + kColor;
    CHECK_EQ(miracle::stripFormatting(raw), "WARNING read this now");
}

TEST(strip_formatting_keeps_the_malformed_leftovers) {
    // Whatever the parser refuses to consume must survive stripping too, or
    // the two disagree about what the message said.
    CHECK_EQ(miracle::stripFormatting(kColor + ",4"), ",4");
    CHECK_EQ(miracle::stripFormatting(kColor + "4,x"), ",x");
    CHECK_EQ(miracle::stripFormatting(kHexColor + "FF00"), "FF00");
    CHECK_EQ(miracle::stripFormatting(kColor + "123"), "3");
    CHECK_EQ(miracle::stripFormatting(""), "");
}

// --- realistic messages ----------------------------------------------------

TEST(realistic_warning_banner) {
    const auto formatted = parsed(kColor + "04,08WARNING" + kReset + " normal");
    CHECK_EQ(formatted.text, "WARNING normal");
    CHECK_EQ(formatted.runs.size(), std::size_t{2});
    CHECK_EQ(runAt(formatted, 0).length, std::size_t{7});
    CHECK_EQ(runAt(formatted, 0).style, coloured(palette(4), palette(8)));
    CHECK_EQ(runAt(formatted, 1).style, plain());
    checkRendersBack(formatted);
}

TEST(realistic_nick_highlight_line) {
    const auto formatted = parsed(kBold + "<" + kColor + "12nick" + kReset + kBold + "> " +
                                  kUnderline + "http://example.org" + kUnderline + " ok");
    CHECK_EQ(formatted.text, "<nick> http://example.org ok");
    CHECK_EQ(formatted.runs.size(), std::size_t{5});
    CHECK_EQ(runAt(formatted, 1).style.foreground, palette(12));
    CHECK(runAt(formatted, 1).style.bold);
    CHECK(runAt(formatted, 3).style.underline && runAt(formatted, 3).style.bold);
    CHECK(!runAt(formatted, 4).style.underline && runAt(formatted, 4).style.bold);
    checkRendersBack(formatted);
}

TEST(realistic_rainbow_greeting) {
    std::string raw;
    for (int i = 0; i < 8; ++i) {
        raw += kColor + std::to_string(i) + "*";
    }
    const auto formatted = parsed(raw);
    CHECK_EQ(formatted.text, "********");
    CHECK_EQ(formatted.runs.size(), std::size_t{8});
    CHECK_EQ(runAt(formatted, 7).style.foreground, palette(7));
    checkRendersBack(formatted);
}

// --- applyFormatting -------------------------------------------------------

TEST(apply_formatting_without_runs_returns_the_text) {
    miracle::FormattedText formatted;
    formatted.text = "no runs describe me";
    CHECK_EQ(miracle::applyFormatting(formatted), formatted.text);
    formatted.text.clear();
    CHECK_EQ(miracle::applyFormatting(formatted), "");
}

TEST(apply_formatting_of_plain_text_adds_nothing) {
    CHECK_EQ(miracle::applyFormatting(parsed("just text")), "just text");
}

TEST(round_trip_of_the_simple_cases) {
    checkRoundTrip("");
    checkRoundTrip("plain");
    checkRoundTrip(kBold + "bold");
    checkRoundTrip(kItalic + kUnderline + "both" + kItalic + "one");
    checkRoundTrip(kMono + kReverse + kStrike + "all three");
}

TEST(round_trip_of_palette_colours) {
    checkRoundTrip(kColor + "4text");
    checkRoundTrip(kColor + "04,08text");
    checkRoundTrip(kColor + "98,00edge");
    checkRoundTrip(kColor + "04,08a" + kColor + "12b" + kColor + "c");
    checkRoundTrip(kColor + "04,08WARNING" + kReset + " normal");
}

TEST(round_trip_of_hex_colours) {
    checkRoundTrip(kHexColor + "FF8800text");
    checkRoundTrip(kHexColor + "FF0000,00FF00text");
    checkRoundTrip(kHexColor + "000000,FFFFFFa" + kReset + "b");
}

TEST(round_trip_of_mixed_palette_and_hex) {
    // The awkward corner: \x04 always writes a foreground, so a run wanting an
    // RGB background with a palette or default foreground needs two codes in
    // the right order.
    checkRoundTrip(kColor + "99,03" + kHexColor + "FF8800x");
    checkRoundTrip(kHexColor + "FF0000,00FF00" + kColor + "99y");
    checkRoundTrip(kHexColor + "FF0000,00FF00" + kColor + "04z");
}

TEST(round_trip_of_a_colour_followed_by_digits) {
    // The rendered foreground has to be zero padded, or "\x034" plus a "2" of
    // text reads back as colour 42.
    checkRoundTrip(kColor + "4" + kBold + kBold + "2 apples");
    checkRoundTrip(kColor + "04,08" + kBold + kBold + "99 bottles");
    checkRoundTrip(kHexColor + "FF8800" + kBold + kBold + "42");
}

TEST(round_trip_of_a_colour_followed_by_a_comma) {
    // The one shape that can be re-read as a background for the code just
    // written. Built by hand because the parser would otherwise eat it.
    checkRendersBack(oneRun(",ABCDEF", coloured(rgb(0xFF0000), miracle::Color{})));
    checkRendersBack(oneRun(",56", coloured(miracle::Color{}, rgb(0x00FF00))));
    checkRendersBack(oneRun(",56", coloured(palette(4), rgb(0x00FF00))));
    checkRendersBack(oneRun(",12", coloured(palette(4), palette(8))));
    checkRendersBack(oneRun(",12", plain()));
}

TEST(round_trip_of_every_colour_combination) {
    const miracle::Color kinds[] = {miracle::Color{}, palette(7), rgb(0x123456)};
    for (const miracle::Color& foreground : kinds) {
        for (const miracle::Color& background : kinds) {
            miracle::TextStyle style = coloured(foreground, background);
            // Text that starts with a comma and carries both decimal and hex
            // digits, so every code the renderer might emit is stress tested.
            checkRendersBack(oneRun(",42,ABCDEF and text", style));
            style.bold = true;
            style.reverse = true;
            checkRendersBack(oneRun(",42,ABCDEF and text", style));
        }
    }
}

TEST(round_trip_of_utf8) {
    checkRoundTrip(kBold + "héllo" + kReset + " 日本語 " + kColor + "04,08ünïcödé");
}

TEST(round_trip_battery) {
    const std::string cases[] = {
        "",
        "plain text",
        kBold + kItalic + kUnderline + kStrike + kMono + kReverse + "everything",
        kColor + "123",
        kColor + "4,text",
        kColor + ",4",
        kColor + "99x",
        kColor,
        kHexColor + "FF00",
        kHexColor + "FF0000,ABC",
        kBold + "a" + kUnderline + "b" + kBold + "c" + kUnderline,
        kColor + "04,08a" + kReset + "b" + kColor + "12c",
        "trailing codes" + kBold + kColor + "04",
    };
    for (const std::string& raw : cases) {
        checkRoundTrip(raw);
    }
}
