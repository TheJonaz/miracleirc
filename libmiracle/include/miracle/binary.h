// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>

namespace miracle {

/// Spells text out as ones and zeros, the way people paste it into a channel:
/// each UTF-8 byte as eight bits, most significant first, a space between
/// bytes. "Hi" is "01001000 01101001".
[[nodiscard]] std::string toBinary(std::string_view text);

/// What the ones and zeros in a line say, or empty when they say nothing.
///
/// A line is read as runs of words made only of 0 and 1, each a whole number
/// of bytes long — "01001000 01101001", or the same with the spaces left out.
/// A run is read when it is at least two bytes, or when it is the whole line,
/// so a stray "10000000" in prose is not taken for a message. It must also
/// decode to printable UTF-8: bits that are not text are left as bits. Two
/// runs in one line are translated each and joined with a space.
[[nodiscard]] std::string fromBinary(std::string_view text);

}  // namespace miracle
