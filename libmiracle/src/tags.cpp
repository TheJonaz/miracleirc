// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/tags.h"

#include <algorithm>

namespace miracle {

const std::string* Tags::find(std::string_view key) const noexcept {
    const auto it = std::find_if(entries_.begin(), entries_.end(),
                                 [key](const Entry& e) { return e.first == key; });
    return it == entries_.end() ? nullptr : &it->second;
}

bool Tags::has(std::string_view key) const noexcept {
    return find(key) != nullptr;
}

std::string_view Tags::value(std::string_view key) const noexcept {
    const std::string* found = find(key);
    return found ? std::string_view(*found) : std::string_view();
}

void Tags::set(std::string key, std::string value) {
    const auto it = std::find_if(entries_.begin(), entries_.end(),
                                 [&key](const Entry& e) { return e.first == key; });
    if (it != entries_.end()) {
        it->second = std::move(value);
        return;
    }
    entries_.emplace_back(std::move(key), std::move(value));
}

}  // namespace miracle
