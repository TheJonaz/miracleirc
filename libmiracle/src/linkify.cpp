// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/linkify.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace miracle {
namespace {

/// The schemes worth making clickable. Deliberately a short list: javascript:,
/// data: and file: are all things a remote stranger should not be able to put
/// one click away, and the rest of IANA's registry means nothing in a chat
/// window. Order does not matter — no two of these prefix each other, since
/// "http://" cannot match where "https://" does.
constexpr std::string_view kSchemes[] = {
    "http://", "https://", "ftp://", "irc://", "ircs://", "gopher://", "mailto:",
};

/// The one host shape people still type without a scheme.
constexpr std::string_view kWwwPrefix = "www.";

bool isSpaceByte(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

/// Everything below 0x20, plus DEL. A formatting-stripped line should hold
/// none of these, so anything left — a BEL out of a CTCP, a code the stripper
/// did not know — ends the span rather than joining it. This is also where
/// the \x07 that a channel name may never contain is ruled out.
bool isControlByte(char c) noexcept {
    const auto byte = static_cast<unsigned char>(c);
    return byte < 0x20 || byte == 0x7F;
}

bool isDigitByte(char c) noexcept { return c >= '0' && c <= '9'; }

bool isAlphaByte(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool isAlnumByte(char c) noexcept { return isAlphaByte(c) || isDigitByte(c); }

char lowerByte(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

/// Compares against an already-lowercase prefix, so schemes match however the
/// sender capitalised them.
bool hasPrefixIgnoreCase(std::string_view text, std::size_t at,
                         std::string_view prefix) noexcept {
    if (text.size() - at < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (lowerByte(text[at + i]) != prefix[i]) {
            return false;
        }
    }
    return true;
}

/// What a URL body may contain. RFC 3986 is far more permissive on paper than
/// any chat line actually is, so the test is inverted: run to the first
/// delimiter. Angle brackets count as delimiters because <https://x> is the
/// conventional way to fence a URL off from the punctuation around it.
bool isUrlByte(char c) noexcept {
    return !isSpaceByte(c) && !isControlByte(c) && c != '<' && c != '>';
}

bool isLocalPartByte(char c) noexcept {
    return isAlnumByte(c) || c == '.' || c == '_' || c == '%' || c == '+' || c == '-';
}

bool isDomainByte(char c) noexcept { return isAlnumByte(c) || c == '.' || c == '-'; }

/// RFC 2812 forbids only space, comma and BEL in a channel name and takes
/// everything else literally. Trailing punctuation is therefore *not* trimmed
/// the way it is for URLs: '.', '!' and '-' are ordinary name characters, and
/// unlike a URL there is no scheme anchoring the guess, so "#foo." is read as
/// a channel somebody may genuinely be sitting in.
bool isChannelByte(char c) noexcept {
    return !isSpaceByte(c) && !isControlByte(c) && c != ',';
}

/// True when `at` may begin a URL or an address.
///
/// Without this the tail of a longer word matches: the "www." inside
/// "sub.www.example.com" and the "http://" inside "xhttp://example.com" both
/// look like starts if the byte in front is ignored. Bytes >= 0x80 are on
/// purpose not word bytes — in CJK text a URL routinely follows a character
/// with no space in between, and that link should still be found.
bool startsWord(std::string_view text, std::size_t at) noexcept {
    if (at == 0) {
        return true;
    }
    const char prev = text[at - 1];
    return !isAlnumByte(prev) && prev != '.' && prev != '-' && prev != '_' &&
           prev != '%' && prev != '+' && prev != '@';
}

/// Whether a span closes more brackets than it opens, which is the signal that
/// the last one belongs to text wrapped around the URL and not to the URL.
bool closesMoreThanItOpens(std::string_view span, char open, char close) noexcept {
    std::size_t opens = 0;
    std::size_t closes = 0;
    for (const char c : span) {
        if (c == open) {
            ++opens;
        } else if (c == close) {
            ++closes;
        }
    }
    return closes > opens;
}

/// Drops the punctuation a sentence leaves stuck to the end of a URL.
///
/// "see https://example.com/foo." ends a sentence, not a path, and the same
/// goes for the quote in `"https://x"`. Closing brackets are dropped only
/// when the span did not open them itself, which keeps the "(b)" in
/// "(https://example.com/a_(b))" while still shedding the paren that closes
/// the one printed in front of the URL.
///
/// `begin` is the first byte after the scheme, so the loop can never chew
/// back into "https://" however odd the rest of the text is.
std::size_t trimUrlTail(std::string_view text, std::size_t begin, std::size_t end) noexcept {
    while (end > begin) {
        const char c = text[end - 1];
        if (c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?' ||
            c == '\'' || c == '"') {
            --end;
            continue;
        }
        const std::string_view span = text.substr(begin, end - begin);
        if ((c == ')' && closesMoreThanItOpens(span, '(', ')')) ||
            (c == ']' && closesMoreThanItOpens(span, '[', ']')) ||
            (c == '}' && closesMoreThanItOpens(span, '{', '}'))) {
            --end;
            continue;
        }
        break;
    }
    return end;
}

/// Spans are carried around as [begin, end) and only turn into a length here,
/// so no detector has to do that arithmetic twice.
Link makeLink(LinkKind kind, std::size_t begin, std::size_t end, std::string target) {
    Link link;
    link.kind = kind;
    link.begin = begin;
    link.length = end - begin;
    link.target = std::move(target);
    return link;
}

std::optional<Link> matchScheme(std::string_view text, std::size_t at) {
    if (!startsWord(text, at)) {
        return std::nullopt;
    }
    for (const std::string_view scheme : kSchemes) {
        if (!hasPrefixIgnoreCase(text, at, scheme)) {
            continue;
        }
        const std::size_t bodyBegin = at + scheme.size();
        std::size_t end = bodyBegin;
        while (end < text.size() && isUrlByte(text[end])) {
            ++end;
        }
        end = trimUrlTail(text, bodyBegin, end);
        // A scheme with nothing behind it addresses nothing, and linking it
        // would only give the user a click that fails.
        if (end == bodyBegin) {
            return std::nullopt;
        }
        return makeLink(LinkKind::Url, at, end, std::string(text.substr(at, end - at)));
    }
    return std::nullopt;
}

/// A host typed without a scheme.
///
/// An alphanumeric is required immediately after "www.", so a trailing "www."
/// at the end of a line — or "www. see below" — does not become a link to
/// nowhere. https is assumed rather than http: guessing the plaintext scheme
/// for text nobody scheme-qualified would be a downgrade every time.
std::optional<Link> matchWww(std::string_view text, std::size_t at) {
    if (!startsWord(text, at) || !hasPrefixIgnoreCase(text, at, kWwwPrefix)) {
        return std::nullopt;
    }
    const std::size_t hostBegin = at + kWwwPrefix.size();
    if (hostBegin >= text.size() || !isAlnumByte(text[hostBegin])) {
        return std::nullopt;
    }
    std::size_t end = hostBegin;
    while (end < text.size() && isUrlByte(text[end])) {
        ++end;
    }
    // That first host byte is alphanumeric, so the trim always leaves it.
    end = trimUrlTail(text, hostBegin, end);
    return makeLink(LinkKind::Url, at, end,
                    "https://" + std::string(text.substr(at, end - at)));
}

/// user@host.tld, shaped rather than RFC 5322 exact.
///
/// The real grammar admits quoted strings and nested comments that nobody
/// types into a chat window, and every one of them is another way to
/// highlight prose that merely contains an '@'. Under-matching here costs a
/// link; over-matching costs trust in the highlighting.
std::optional<Link> matchEmail(std::string_view text, std::size_t at) {
    if (!startsWord(text, at) || !isLocalPartByte(text[at])) {
        return std::nullopt;
    }
    std::size_t localEnd = at;
    while (localEnd < text.size() && isLocalPartByte(text[localEnd])) {
        ++localEnd;
    }
    if (localEnd >= text.size() || text[localEnd] != '@') {
        return std::nullopt;
    }

    const std::size_t domainBegin = localEnd + 1;
    std::size_t end = domainBegin;
    while (end < text.size() && isDomainByte(text[end])) {
        ++end;
    }
    // A sentence's full stop scans as a domain byte, so shed it (and a stray
    // hyphen) before judging the TLD: "mail me@example.com." must still work.
    while (end > domainBegin && (text[end - 1] == '.' || text[end - 1] == '-')) {
        --end;
    }

    const std::string_view domain = text.substr(domainBegin, end - domainBegin);
    const std::size_t dot = domain.rfind('.');
    // dot == 0 would mean a domain of ".com": no host, only a suffix.
    if (dot == std::string_view::npos || dot == 0) {
        return std::nullopt;
    }
    const std::string_view tld = domain.substr(dot + 1);
    if (tld.size() < 2) {
        return std::nullopt;
    }
    for (const char c : tld) {
        if (!isAlphaByte(c)) {
            return std::nullopt;
        }
    }
    return makeLink(LinkKind::Email, at, end,
                    "mailto:" + std::string(text.substr(at, end - at)));
}

std::optional<Link> matchChannel(std::string_view text, std::size_t at,
                                 std::string_view chanTypes) {
    if (chanTypes.find(text[at]) == std::string_view::npos) {
        return std::nullopt;
    }
    // "C#" and "abc#def": a prefix byte glued to the back of a word is part of
    // that word. Only punctuation, whitespace or the start of the line may
    // stand in front of a channel name.
    if (at > 0 && isAlnumByte(text[at - 1])) {
        return std::nullopt;
    }
    std::size_t end = at + 1;
    while (end < text.size() && isChannelByte(text[end])) {
        ++end;
    }
    // A lone '#' is punctuation — "issue #" or the start of "# 5".
    if (end == at + 1) {
        return std::nullopt;
    }
    // Nor is a run of symbols: "#####....." in a piece of ASCII art, or a
    // "#!" divider. A name needs a letter or digit somewhere — bytes >= 0x80
    // count, so a channel named in another script is still found.
    const std::string_view name = text.substr(at + 1, end - at - 1);
    if (std::none_of(name.begin(), name.end(), [](char c) {
            return isAlnumByte(c) || static_cast<unsigned char>(c) >= 0x80;
        })) {
        return std::nullopt;
    }
    return makeLink(LinkKind::Channel, at, end, std::string(text.substr(at, end - at)));
}

/// Keeps the stronger of two candidates that begin at the same byte: the
/// longer one, and on an exact tie the incumbent — which makes the order the
/// detectors are run in the documented tie-break.
void keepBest(std::optional<Link>& best, std::optional<Link> candidate) {
    if (candidate && (!best || candidate->length > best->length)) {
        best = std::move(candidate);
    }
}

}  // namespace

std::vector<Link> detectLinks(std::string_view text, std::string_view chanTypes) {
    std::vector<Link> links;

    // One left-to-right pass, jumping past whatever was accepted. That is what
    // makes the results sorted and non-overlapping without a sort or a filter
    // afterwards: an accepted span starts earlier than anything still ahead,
    // and the earlier start is what the overlap rule prefers.
    std::size_t at = 0;
    while (at < text.size()) {
        std::optional<Link> best;
        keepBest(best, matchScheme(text, at));
        // Ahead of matchWww so that "www.a@b.com", where both match the same
        // bytes, is reported as the address it plainly is.
        keepBest(best, matchEmail(text, at));
        keepBest(best, matchWww(text, at));
        keepBest(best, matchChannel(text, at, chanTypes));

        if (!best) {
            ++at;
            continue;
        }
        at = best->begin + best->length;
        links.push_back(std::move(*best));
    }

    return links;
}

}  // namespace miracle
