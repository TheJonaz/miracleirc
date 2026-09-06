// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/message.h"

#include <algorithm>
#include <cctype>

namespace miracle {

std::string Prefix::str() const {
    std::string out = nick;
    if (!user.empty()) {
        out.push_back('!');
        out += user;
    }
    if (!host.empty()) {
        out.push_back('@');
        out += host;
    }
    return out;
}

bool Message::isNumeric() const noexcept {
    return command.size() == 3 &&
           std::all_of(command.begin(), command.end(),
                       [](unsigned char c) { return std::isdigit(c) != 0; });
}

int Message::numeric() const noexcept {
    if (!isNumeric()) {
        return -1;
    }
    return (command[0] - '0') * 100 + (command[1] - '0') * 10 + (command[2] - '0');
}

std::string_view Message::param(std::size_t index) const noexcept {
    return index < params.size() ? std::string_view(params[index]) : std::string_view();
}

}  // namespace miracle
