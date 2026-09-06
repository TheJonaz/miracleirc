// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/isupport.h"

#include <algorithm>
#include <charconv>

namespace miracle {
namespace {

/// ISUPPORT values escape a few characters as \xHH. Rare, but NETWORK names
/// with spaces do occur.
std::string unescapeValue(std::string_view raw) {
    if (raw.find("\\x") == std::string_view::npos) {
        return std::string(raw);
    }
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 3 < raw.size() && (raw[i + 1] == 'x' || raw[i + 1] == 'X')) {
            int value = 0;
            const char* first = raw.data() + i + 2;
            const auto [ptr, ec] = std::from_chars(first, first + 2, value, 16);
            if (ec == std::errc() && ptr == first + 2) {
                out.push_back(static_cast<char>(value));
                i += 3;
                continue;
            }
        }
        out.push_back(raw[i]);
    }
    return out;
}

}  // namespace

// --- PrefixMap ------------------------------------------------------------

bool PrefixMap::isMode(char mode) const noexcept {
    return modes.find(mode) != std::string::npos;
}

bool PrefixMap::isPrefix(char prefix) const noexcept {
    return prefixes.find(prefix) != std::string::npos;
}

char PrefixMap::prefixForMode(char mode) const noexcept {
    const std::size_t index = modes.find(mode);
    return index < prefixes.size() ? prefixes[index] : '\0';
}

char PrefixMap::modeForPrefix(char prefix) const noexcept {
    const std::size_t index = prefixes.find(prefix);
    return index < modes.size() ? modes[index] : '\0';
}

int PrefixMap::rank(char prefix) const noexcept {
    const std::size_t index = prefixes.find(prefix);
    if (index == std::string::npos) {
        return static_cast<int>(prefixes.size());
    }
    return static_cast<int>(index);
}

char PrefixMap::highest(std::string_view heldPrefixes) const noexcept {
    char best = '\0';
    int bestRank = static_cast<int>(prefixes.size()) + 1;
    for (const char c : heldPrefixes) {
        const int r = rank(c);
        if (r < bestRank) {
            bestRank = r;
            best = c;
        }
    }
    return best;
}

bool PrefixMap::assign(std::string_view value) {
    // Expected shape: (modes)prefixes, with the two halves the same length.
    if (value.size() < 2 || value.front() != '(') {
        return false;
    }
    const std::size_t close = value.find(')');
    if (close == std::string_view::npos) {
        return false;
    }
    const std::string_view newModes = value.substr(1, close - 1);
    const std::string_view newPrefixes = value.substr(close + 1);
    if (newModes.size() != newPrefixes.size()) {
        return false;
    }
    modes = std::string(newModes);
    prefixes = std::string(newPrefixes);
    return true;
}

// --- ChanModes ------------------------------------------------------------

ChanModes::Kind ChanModes::kindOf(char mode) const noexcept {
    if (list.find(mode) != std::string::npos) return Kind::List;
    if (param.find(mode) != std::string::npos) return Kind::Param;
    if (paramOnSet.find(mode) != std::string::npos) return Kind::ParamOnSet;
    if (flag.find(mode) != std::string::npos) return Kind::Flag;
    return Kind::Unknown;
}

bool ChanModes::takesParam(char mode, bool adding) const noexcept {
    switch (kindOf(mode)) {
        case Kind::List:
        case Kind::Param:
            return true;
        case Kind::ParamOnSet:
            return adding;
        case Kind::Flag:
            return false;
        case Kind::Unknown:
            // An unannounced mode is assumed to take no parameter. Guessing
            // the other way would consume an argument that belongs to the
            // next mode and desynchronise the rest of the line.
            return false;
    }
    return false;
}

bool ChanModes::assign(std::string_view value) {
    std::vector<std::string_view> groups;
    std::size_t start = 0;
    while (start <= value.size()) {
        const std::size_t comma = value.find(',', start);
        if (comma == std::string_view::npos) {
            groups.push_back(value.substr(start));
            break;
        }
        groups.push_back(value.substr(start, comma - start));
        start = comma + 1;
    }
    if (groups.size() < 4) {
        return false;
    }
    list = std::string(groups[0]);
    param = std::string(groups[1]);
    paramOnSet = std::string(groups[2]);
    flag = std::string(groups[3]);
    return true;
}

// --- ISupport -------------------------------------------------------------

void ISupport::reset() {
    tokens_.clear();
    caseMapping_ = CaseMapping::Rfc1459;
    prefixes_ = PrefixMap{};
    chanModes_ = ChanModes{};
    chanTypes_ = "#&";
    network_.clear();
}

void ISupport::apply(const Message& message) {
    // Parameters are: <nick> <token>... :<human readable trailer>
    // The first is our own nick and the last is prose, so both are skipped.
    if (message.params.size() < 2) {
        return;
    }
    const std::size_t last = message.params.size() - (message.trailing ? 1 : 0);
    for (std::size_t i = 1; i < last; ++i) {
        applyToken(message.params[i]);
    }
}

void ISupport::applyToken(std::string_view token) {
    if (token.empty()) {
        return;
    }
    if (token.front() == '-') {
        clearToken(token.substr(1));
        return;
    }

    const std::size_t eq = token.find('=');
    const std::string_view key = token.substr(0, eq);
    const std::string value =
        eq == std::string_view::npos ? std::string() : unescapeValue(token.substr(eq + 1));
    if (key.empty()) {
        return;
    }

    if (key == "CASEMAPPING") {
        caseMapping_ = caseMappingFromName(value);
    } else if (key == "PREFIX") {
        // An empty PREFIX means the network has no status modes at all.
        if (value.empty()) {
            prefixes_ = PrefixMap{"", ""};
        } else {
            prefixes_.assign(value);
        }
    } else if (key == "CHANMODES") {
        chanModes_.assign(value);
    } else if (key == "CHANTYPES") {
        chanTypes_ = value;
    } else if (key == "NETWORK") {
        network_ = value;
    }

    setToken(std::string(key), value);
}

void ISupport::setToken(std::string key, std::string value) {
    const auto it = std::find_if(tokens_.begin(), tokens_.end(),
                                 [&key](const auto& e) { return e.first == key; });
    if (it != tokens_.end()) {
        it->second = std::move(value);
        return;
    }
    tokens_.emplace_back(std::move(key), std::move(value));
}

void ISupport::clearToken(std::string_view key) {
    const auto it = std::find_if(tokens_.begin(), tokens_.end(),
                                 [key](const auto& e) { return e.first == key; });
    if (it != tokens_.end()) {
        tokens_.erase(it);
    }

    // Negating a token restores the protocol default rather than leaving the
    // last announced value in place.
    if (key == "CASEMAPPING") {
        caseMapping_ = CaseMapping::Rfc1459;
    } else if (key == "PREFIX") {
        prefixes_ = PrefixMap{};
    } else if (key == "CHANMODES") {
        chanModes_ = ChanModes{};
    } else if (key == "CHANTYPES") {
        chanTypes_ = "#&";
    } else if (key == "NETWORK") {
        network_.clear();
    }
}

bool ISupport::has(std::string_view key) const noexcept {
    return std::any_of(tokens_.begin(), tokens_.end(),
                       [key](const auto& e) { return e.first == key; });
}

std::string_view ISupport::raw(std::string_view key) const noexcept {
    const auto it = std::find_if(tokens_.begin(), tokens_.end(),
                                 [key](const auto& e) { return e.first == key; });
    return it == tokens_.end() ? std::string_view() : std::string_view(it->second);
}

int ISupport::number(std::string_view key, int fallback) const noexcept {
    const std::string_view value = raw(key);
    if (value.empty()) {
        return fallback;
    }
    int parsed = 0;
    const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (ec != std::errc() || ptr != value.data() + value.size()) {
        return fallback;
    }
    return parsed;
}

bool ISupport::isChannel(std::string_view target) const noexcept {
    return !target.empty() && chanTypes_.find(target.front()) != std::string::npos;
}

}  // namespace miracle
