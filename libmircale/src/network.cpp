// SPDX-License-Identifier: GPL-3.0-or-later

#include "mircale/network.h"

#include <algorithm>

namespace mircale {

// --- Channel --------------------------------------------------------------

User& Channel::addUser(User user, CaseMapping mapping) {
    if (User* existing = findUser(user.nick, mapping)) {
        // Keep the prefixes we already know about: a JOIN carries none, and
        // overwriting would drop status learned from an earlier NAMES.
        std::string keptPrefixes =
            user.prefixes.empty() ? existing->prefixes : std::move(user.prefixes);
        *existing = std::move(user);
        existing->prefixes = std::move(keptPrefixes);
        return *existing;
    }
    users_.push_back(std::move(user));
    return users_.back();
}

bool Channel::removeUser(std::string_view nick, CaseMapping mapping) {
    const auto it = std::find_if(users_.begin(), users_.end(), [&](const User& u) {
        return iequals(u.nick, nick, mapping);
    });
    if (it == users_.end()) {
        return false;
    }
    users_.erase(it);
    return true;
}

User* Channel::findUser(std::string_view nick, CaseMapping mapping) noexcept {
    const auto it = std::find_if(users_.begin(), users_.end(), [&](const User& u) {
        return iequals(u.nick, nick, mapping);
    });
    return it == users_.end() ? nullptr : &*it;
}

const User* Channel::findUser(std::string_view nick, CaseMapping mapping) const noexcept {
    const auto it = std::find_if(users_.begin(), users_.end(), [&](const User& u) {
        return iequals(u.nick, nick, mapping);
    });
    return it == users_.end() ? nullptr : &*it;
}

bool Channel::renameUser(std::string_view from, std::string_view to, CaseMapping mapping) {
    User* user = findUser(from, mapping);
    if (user == nullptr) {
        return false;
    }
    user->nick = std::string(to);
    return true;
}

void Channel::grantPrefix(std::string_view nick, char prefix, const PrefixMap& prefixes,
                          CaseMapping mapping) {
    User* user = findUser(nick, mapping);
    if (user == nullptr || user->hasPrefix(prefix)) {
        return;
    }
    user->prefixes.push_back(prefix);
    std::sort(user->prefixes.begin(), user->prefixes.end(),
              [&prefixes](char a, char b) { return prefixes.rank(a) < prefixes.rank(b); });
}

void Channel::revokePrefix(std::string_view nick, char prefix, CaseMapping mapping) {
    User* user = findUser(nick, mapping);
    if (user == nullptr) {
        return;
    }
    const std::size_t at = user->prefixes.find(prefix);
    if (at != std::string::npos) {
        user->prefixes.erase(at, 1);
    }
}

void Channel::sortUsers(const PrefixMap& prefixes, CaseMapping mapping) {
    std::sort(users_.begin(), users_.end(), [&](const User& a, const User& b) {
        const int rankA = prefixes.rank(prefixes.highest(a.prefixes));
        const int rankB = prefixes.rank(prefixes.highest(b.prefixes));
        if (rankA != rankB) {
            return rankA < rankB;
        }
        return fold(a.nick, mapping) < fold(b.nick, mapping);
    });
}

// --- Network --------------------------------------------------------------

std::string_view Network::name() const noexcept {
    const std::string_view announced = isupport_.networkName();
    return announced.empty() ? std::string_view(host_) : announced;
}

Channel& Network::addChannel(std::string name) {
    if (Channel* existing = channel(name)) {
        return *existing;
    }
    channels_.emplace_back(std::move(name));
    return channels_.back();
}

bool Network::removeChannel(std::string_view name) {
    const auto it = std::find_if(channels_.begin(), channels_.end(), [&](const Channel& c) {
        return iequals(c.name(), name, caseMapping());
    });
    if (it == channels_.end()) {
        return false;
    }
    channels_.erase(it);
    return true;
}

Channel* Network::channel(std::string_view name) noexcept {
    const auto it = std::find_if(channels_.begin(), channels_.end(), [&](const Channel& c) {
        return iequals(c.name(), name, caseMapping());
    });
    return it == channels_.end() ? nullptr : &*it;
}

const Channel* Network::channel(std::string_view name) const noexcept {
    const auto it = std::find_if(channels_.begin(), channels_.end(), [&](const Channel& c) {
        return iequals(c.name(), name, caseMapping());
    });
    return it == channels_.end() ? nullptr : &*it;
}

std::vector<std::string> Network::removeUserEverywhere(std::string_view nick) {
    std::vector<std::string> affected;
    for (Channel& c : channels_) {
        if (c.removeUser(nick, caseMapping())) {
            affected.push_back(c.name());
        }
    }
    return affected;
}

std::vector<std::string> Network::renameUserEverywhere(std::string_view from,
                                                       std::string_view to) {
    std::vector<std::string> affected;
    for (Channel& c : channels_) {
        if (c.renameUser(from, to, caseMapping())) {
            affected.push_back(c.name());
        }
    }
    return affected;
}

void Network::reset() {
    channels_.clear();
    isupport_.reset();
    myNick_.clear();
}

}  // namespace mircale
