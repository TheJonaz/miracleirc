// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "miracle/isupport.h"
#include "miracle/message.h"

namespace miracle {

/// One member of a channel.
struct User {
    std::string nick;
    std::string user;
    std::string host;

    /// Services account this user is logged in as, learned from extended-join
    /// and account-notify. Empty when unknown or logged out.
    std::string account;

    /// Whether the user is marked away, tracked live from away-notify. Shown
    /// dimmed in the member list.
    bool away = false;

    /// Status prefixes this user holds here, e.g. "@" or "@+". Kept sorted
    /// most-privileged first so that front() is the one to display.
    std::string prefixes;

    [[nodiscard]] bool hasPrefix(char prefix) const noexcept {
        return prefixes.find(prefix) != std::string::npos;
    }
};

/// A channel we are in, and who else is.
///
/// Nick lookups fold case through the network's CaseMapping, which the caller
/// supplies rather than the channel storing it — the mapping can change when
/// a late 005 arrives, and a stale copy per channel would be a silent source
/// of duplicate users.
class Channel {
public:
    explicit Channel(std::string name) : name_(std::move(name)) {}

    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] const std::string& topic() const noexcept { return topic_; }
    void setTopic(std::string topic) { topic_ = std::move(topic); }

    [[nodiscard]] const std::string& modes() const noexcept { return modes_; }
    void setModes(std::string modes) { modes_ = std::move(modes); }

    [[nodiscard]] const std::vector<User>& users() const noexcept { return users_; }
    [[nodiscard]] std::size_t userCount() const noexcept { return users_.size(); }

    /// Adds a user, or updates the existing entry if the nick is already
    /// present. Returns a reference to the stored user either way.
    User& addUser(User user, CaseMapping mapping);

    bool removeUser(std::string_view nick, CaseMapping mapping);

    [[nodiscard]] User* findUser(std::string_view nick, CaseMapping mapping) noexcept;
    [[nodiscard]] const User* findUser(std::string_view nick,
                                       CaseMapping mapping) const noexcept;

    [[nodiscard]] bool hasUser(std::string_view nick, CaseMapping mapping) const noexcept {
        return findUser(nick, mapping) != nullptr;
    }

    bool renameUser(std::string_view from, std::string_view to, CaseMapping mapping);

    /// Grants a status prefix, keeping the user's prefix string ordered by
    /// the network's ranking. No-op if already held.
    void grantPrefix(std::string_view nick, char prefix, const PrefixMap& prefixes,
                     CaseMapping mapping);

    void revokePrefix(std::string_view nick, char prefix, CaseMapping mapping);

    /// Sorts members by status then by folded nick — the order a nick list
    /// displays them in.
    void sortUsers(const PrefixMap& prefixes, CaseMapping mapping);

private:
    std::string name_;
    std::string topic_;
    std::string modes_;
    std::vector<User> users_;
};

/// One server connection's view of the world: who we are, what the server
/// told us it supports, and which channels we are in.
class Network {
public:
    [[nodiscard]] const std::string& myNick() const noexcept { return myNick_; }
    void setMyNick(std::string nick) { myNick_ = std::move(nick); }

    [[nodiscard]] ISupport& isupport() noexcept { return isupport_; }
    [[nodiscard]] const ISupport& isupport() const noexcept { return isupport_; }

    [[nodiscard]] CaseMapping caseMapping() const noexcept { return isupport_.caseMapping(); }

    /// The network's announced name, falling back to the host we dialled.
    [[nodiscard]] std::string_view name() const noexcept;
    void setHost(std::string host) { host_ = std::move(host); }
    [[nodiscard]] const std::string& host() const noexcept { return host_; }

    [[nodiscard]] const std::vector<Channel>& channels() const noexcept { return channels_; }
    [[nodiscard]] std::vector<Channel>& channels() noexcept { return channels_; }

    Channel& addChannel(std::string name);
    bool removeChannel(std::string_view name);
    [[nodiscard]] Channel* channel(std::string_view name) noexcept;
    [[nodiscard]] const Channel* channel(std::string_view name) const noexcept;

    /// Removes a nick from every channel, returning the ones they were in.
    /// Used for QUIT, which names no channel of its own.
    std::vector<std::string> removeUserEverywhere(std::string_view nick);

    /// Renames a nick across every channel it appears in.
    std::vector<std::string> renameUserEverywhere(std::string_view from, std::string_view to);

    [[nodiscard]] bool isChannel(std::string_view target) const noexcept {
        return isupport_.isChannel(target);
    }

    [[nodiscard]] bool isMe(std::string_view nick) const noexcept {
        return iequals(nick, myNick_, caseMapping());
    }

    void reset();

private:
    std::string myNick_;
    std::string host_;
    ISupport isupport_;
    std::vector<Channel> channels_;
};

}  // namespace miracle
