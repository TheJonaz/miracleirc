// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace miracle {

/// IRCv3 message tags.
///
/// Backed by a vector rather than a map for two reasons: tag counts are tiny
/// (a handful per message, capped by the server's line limit), and insertion
/// order must survive so that serialize() can reproduce the wire form of a
/// message we parsed.
///
/// A tag may be present but valueless (`@foo`), which is distinct from being
/// absent. Use has() to tell those apart; value() collapses both to "".
class Tags {
public:
    using Entry = std::pair<std::string, std::string>;

    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

    [[nodiscard]] bool has(std::string_view key) const noexcept;

    /// Returns nullptr when the key is absent. A valueless tag yields a
    /// pointer to an empty string.
    [[nodiscard]] const std::string* find(std::string_view key) const noexcept;

    /// The tag's value, or "" when the tag is absent or valueless.
    ///
    /// Borrows: the view is valid only while this Tags object lives and is
    /// not modified. Copy it before letting the owning Message go out of
    /// scope.
    [[nodiscard]] std::string_view value(std::string_view key) const noexcept;

    /// Inserts the tag, or overwrites it in place if the key already exists.
    /// Overwriting keeps the original position in the ordering.
    void set(std::string key, std::string value);

    void clear() noexcept { entries_.clear(); }

    [[nodiscard]] const std::vector<Entry>& entries() const noexcept { return entries_; }

    [[nodiscard]] auto begin() const noexcept { return entries_.begin(); }
    [[nodiscard]] auto end() const noexcept { return entries_.end(); }

    [[nodiscard]] bool operator==(const Tags& other) const noexcept {
        return entries_ == other.entries_;
    }

private:
    std::vector<Entry> entries_;
};

}  // namespace miracle
