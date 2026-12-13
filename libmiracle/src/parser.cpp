// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/parser.h"

#include <algorithm>
#include <cctype>

namespace miracle {
namespace {

constexpr char kSpace = ' ';

void skipSpaces(std::string_view& text) noexcept {
    std::size_t i = 0;
    while (i < text.size() && text[i] == kSpace) {
        ++i;
    }
    text.remove_prefix(i);
}

/// Consumes everything up to the next space and returns it. The space itself
/// is left in place for skipSpaces() to handle, so that runs of spaces are
/// dealt with in exactly one location.
std::string_view takeToken(std::string_view& text) noexcept {
    const std::size_t end = text.find(kSpace);
    const std::string_view token = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end);
    return token;
}

/// Reverses the IRCv3 tag value escaping.
///
/// The spec defines five sequences and says an undefined one drops its
/// backslash and keeps the character, so `\q` becomes `q`. A backslash at the
/// very end of a value has nothing to escape and is discarded.
std::string unescapeTagValue(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] != '\\') {
            out.push_back(raw[i]);
            continue;
        }
        if (i + 1 >= raw.size()) {
            break;
        }
        switch (raw[++i]) {
            case ':': out.push_back(';'); break;
            case 's': out.push_back(kSpace); break;
            case '\\': out.push_back('\\'); break;
            case 'r': out.push_back('\r'); break;
            case 'n': out.push_back('\n'); break;
            default: out.push_back(raw[i]); break;
        }
    }
    return out;
}

std::string escapeTagValue(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (const char c : raw) {
        switch (c) {
            case ';': out += "\\:"; break;
            case kSpace: out += "\\s"; break;
            case '\\': out += "\\\\"; break;
            case '\r': out += "\\r"; break;
            case '\n': out += "\\n"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

/// Splits the tag field (the text after '@', before the separating space).
///
/// Empty items from `;;` or a trailing `;` are skipped rather than treated as
/// errors — they carry no information and no server benefits from us dropping
/// the whole message over one.
void parseTags(std::string_view field, Tags& out) {
    while (!field.empty()) {
        const std::size_t semi = field.find(';');
        const std::string_view item = field.substr(0, semi);
        field.remove_prefix(semi == std::string_view::npos ? field.size() : semi + 1);

        if (item.empty()) {
            continue;
        }
        const std::size_t eq = item.find('=');
        if (eq == std::string_view::npos) {
            out.set(std::string(item), std::string());
        } else {
            out.set(std::string(item.substr(0, eq)), unescapeTagValue(item.substr(eq + 1)));
        }
    }
}

/// Splits nick!user@host, tolerating the shorter forms.
///
/// The first '@' after the '!' ends the user part. Neither nicks nor idents
/// may contain '@', so there is no ambiguity to resolve — searching from the
/// '!' simply keeps a stray '@' in a malformed nick from being read as the
/// host boundary.
Prefix parsePrefix(std::string_view field) {
    Prefix prefix;
    const std::size_t bang = field.find('!');
    const std::size_t at =
        field.find('@', bang == std::string_view::npos ? 0 : bang + 1);

    if (bang != std::string_view::npos) {
        prefix.nick = std::string(field.substr(0, bang));
        if (at != std::string_view::npos) {
            prefix.user = std::string(field.substr(bang + 1, at - bang - 1));
            prefix.host = std::string(field.substr(at + 1));
        } else {
            prefix.user = std::string(field.substr(bang + 1));
        }
    } else if (at != std::string_view::npos) {
        prefix.nick = std::string(field.substr(0, at));
        prefix.host = std::string(field.substr(at + 1));
    } else {
        prefix.nick = std::string(field);
    }
    return prefix;
}

bool isValidCommand(std::string_view command) noexcept {
    if (command.empty()) {
        return false;
    }
    const bool allDigits = std::all_of(command.begin(), command.end(), [](unsigned char c) {
        return std::isdigit(c) != 0;
    });
    if (allDigits) {
        return command.size() == 3;
    }
    return std::all_of(command.begin(), command.end(),
                       [](unsigned char c) { return std::isalpha(c) != 0; });
}

std::string toUpper(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return out;
}

/// A parameter must be introduced by ':' when it is empty, begins with ':',
/// or contains a space — the three shapes that cannot be read back as a plain
/// token.
bool needsColon(const std::string& param) noexcept {
    return param.empty() || param.front() == ':' ||
           param.find(kSpace) != std::string::npos;
}

/// Appends `text` with the bytes that would end the line taken out.
///
/// CR, LF and NUL cannot be part of anything on an IRC line: the first two
/// end it, and servers differ on whether a bare CR does. Left in, a parameter
/// carrying one would turn the rest of itself into a second command — and
/// parameters are routinely built from what a stranger sent (a CTCP PING is
/// echoed back verbatim) or from an unescaped message tag. So they are
/// dropped here, at the one place every outgoing line passes through.
void appendSafe(std::string& out, std::string_view text) {
    for (const char c : text) {
        if (c != '\r' && c != '\n' && c != '\0') {
            out.push_back(c);
        }
    }
}

}  // namespace

std::string_view describe(ParseError error) noexcept {
    switch (error) {
        case ParseError::None: return "none";
        case ParseError::EmptyLine: return "empty line";
        case ParseError::MissingCommand: return "missing command";
        case ParseError::EmptyPrefix: return "empty prefix";
        case ParseError::InvalidCommand: return "invalid command";
    }
    return "unknown";
}

ParseResult parse(std::string_view line) {
    ParseResult result;

    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
        line.remove_suffix(1);
    }
    skipSpaces(line);
    if (line.empty()) {
        result.error = ParseError::EmptyLine;
        return result;
    }

    if (line.front() == '@') {
        line.remove_prefix(1);
        parseTags(takeToken(line), result.message.tags);
        skipSpaces(line);
        if (line.empty()) {
            result.error = ParseError::MissingCommand;
            return result;
        }
    }

    if (line.front() == ':') {
        line.remove_prefix(1);
        const std::string_view field = takeToken(line);
        if (field.empty()) {
            result.error = ParseError::EmptyPrefix;
            return result;
        }
        result.message.prefix = parsePrefix(field);
        skipSpaces(line);
        if (line.empty()) {
            result.error = ParseError::MissingCommand;
            return result;
        }
    }

    const std::string_view command = takeToken(line);
    if (!isValidCommand(command)) {
        result.error = ParseError::InvalidCommand;
        return result;
    }
    result.message.command = toUpper(command);

    // Parameters. A ':' introduces the trailing parameter, which runs to the
    // end of the line and may itself contain spaces and further colons.
    while (true) {
        skipSpaces(line);
        if (line.empty()) {
            break;
        }
        if (line.front() == ':') {
            line.remove_prefix(1);
            result.message.params.emplace_back(line);
            result.message.trailing = true;
            break;
        }
        result.message.params.emplace_back(takeToken(line));
    }

    return result;
}

std::string serialize(const Message& message) {
    std::string out;

    if (!message.tags.empty()) {
        out.push_back('@');
        bool first = true;
        for (const auto& [key, value] : message.tags.entries()) {
            if (!first) {
                out.push_back(';');
            }
            first = false;
            appendSafe(out, key);
            if (!value.empty()) {
                out.push_back('=');
                out += escapeTagValue(value);
            }
        }
        out.push_back(kSpace);
    }

    if (!message.prefix.empty()) {
        out.push_back(':');
        appendSafe(out, message.prefix.str());
        out.push_back(kSpace);
    }

    appendSafe(out, message.command);

    for (std::size_t i = 0; i < message.params.size(); ++i) {
        const std::string& param = message.params[i];
        const bool isLast = (i + 1 == message.params.size());
        out.push_back(kSpace);
        if (isLast && (message.trailing || needsColon(param))) {
            out.push_back(':');
        }
        appendSafe(out, param);
    }

    return out;
}

}  // namespace miracle
