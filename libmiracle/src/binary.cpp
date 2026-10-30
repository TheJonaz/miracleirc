// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/binary.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace miracle {
namespace {

bool isSpaceByte(char c) noexcept {
    return c == ' ' || c == '\t';
}

/// A word that could be part of a binary run: only 0 and 1, whole bytes.
bool isBinaryWord(std::string_view word) noexcept {
    if (word.empty() || word.size() % 8 != 0) {
        return false;
    }
    for (const char c : word) {
        if (c != '0' && c != '1') {
            return false;
        }
    }
    return true;
}

/// Whether `bytes` is well-formed UTF-8 with nothing unprintable in it. The
/// check that keeps a run of bits that happens to be byte-aligned from being
/// shown as a scatter of control characters.
bool isPrintableUtf8(std::string_view bytes) noexcept {
    std::size_t i = 0;
    while (i < bytes.size()) {
        const auto lead = static_cast<unsigned char>(bytes[i]);
        std::size_t extra = 0;
        if (lead < 0x80) {
            if (lead < 0x20 || lead == 0x7f) {
                return false;
            }
        } else if ((lead & 0xe0) == 0xc0 && lead >= 0xc2) {
            extra = 1;
        } else if ((lead & 0xf0) == 0xe0) {
            extra = 2;
        } else if ((lead & 0xf8) == 0xf0 && lead <= 0xf4) {
            extra = 3;
        } else {
            return false;
        }
        if (i + extra >= bytes.size() && extra > 0) {
            return false;  // cut off mid-character
        }
        for (std::size_t k = 1; k <= extra; ++k) {
            if ((static_cast<unsigned char>(bytes[i + k]) & 0xc0) != 0x80) {
                return false;
            }
        }
        i += extra + 1;
    }
    return true;
}

/// The bytes the concatenated bits of a run spell, if they are text.
std::optional<std::string> decodeRun(std::string_view bits) {
    std::string out;
    out.reserve(bits.size() / 8);
    for (std::size_t at = 0; at + 8 <= bits.size(); at += 8) {
        unsigned value = 0;
        for (std::size_t k = 0; k < 8; ++k) {
            value = (value << 1U) | (bits[at + k] == '1' ? 1U : 0U);
        }
        out.push_back(static_cast<char>(value));
    }
    if (!isPrintableUtf8(out)) {
        return std::nullopt;
    }
    return out;
}

}  // namespace

std::string toBinary(std::string_view text) {
    std::string out;
    out.reserve(text.size() * 9);
    for (const char c : text) {
        if (!out.empty()) {
            out.push_back(' ');
        }
        const auto byte = static_cast<unsigned char>(c);
        for (int bit = 7; bit >= 0; --bit) {
            out.push_back(((byte >> static_cast<unsigned>(bit)) & 1U) != 0 ? '1' : '0');
        }
    }
    return out;
}

std::string fromBinary(std::string_view text) {
    // Split into words, remembering whether each is a candidate.
    std::vector<std::string_view> words;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && isSpaceByte(text[i])) {
            ++i;
        }
        const std::size_t start = i;
        while (i < text.size() && !isSpaceByte(text[i])) {
            ++i;
        }
        if (i > start) {
            words.push_back(text.substr(start, i - start));
        }
    }

    std::string out;
    std::size_t w = 0;
    while (w < words.size()) {
        if (!isBinaryWord(words[w])) {
            ++w;
            continue;
        }
        const std::size_t first = w;
        std::string bits;
        while (w < words.size() && isBinaryWord(words[w])) {
            bits += words[w];
            ++w;
        }
        const bool wholeLine = first == 0 && w == words.size();
        if (bits.size() < 16 && !wholeLine) {
            continue;
        }
        if (const auto decoded = decodeRun(bits)) {
            if (!out.empty()) {
                out.push_back(' ');
            }
            out += *decoded;
        }
    }
    return out;
}

}  // namespace miracle
