// SPDX-License-Identifier: GPL-3.0-or-later

#include "mircale/session.h"

#include <algorithm>

#include "mircale/parser.h"

namespace mircale {
namespace {

constexpr char kCtcpDelimiter = '\001';
constexpr std::string_view kActionPrefix = "ACTION ";

/// CTCP payloads are wrapped in \001. ACTION is the one every client shows
/// inline rather than as a protocol exchange, so it is unwrapped here; the
/// rest wait for the CTCP work in F4.
bool extractAction(std::string_view text, std::string& out) {
    if (text.size() < 2 || text.front() != kCtcpDelimiter) {
        return false;
    }
    std::string_view body = text.substr(1);
    if (!body.empty() && body.back() == kCtcpDelimiter) {
        body.remove_suffix(1);
    }
    if (body.size() < kActionPrefix.size() || body.substr(0, kActionPrefix.size()) != kActionPrefix) {
        return false;
    }
    out = std::string(body.substr(kActionPrefix.size()));
    return true;
}

/// Splits a NAMES entry such as "@+nick" into its prefixes and the nick.
std::pair<std::string, std::string> splitNamesEntry(std::string_view entry,
                                                    const PrefixMap& prefixes) {
    std::size_t i = 0;
    while (i < entry.size() && prefixes.isPrefix(entry[i])) {
        ++i;
    }
    return {std::string(entry.substr(0, i)), std::string(entry.substr(i))};
}

std::vector<std::string_view> splitOnSpaces(std::string_view text) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && text[i] == ' ') {
            ++i;
        }
        const std::size_t start = i;
        while (i < text.size() && text[i] != ' ') {
            ++i;
        }
        if (i > start) {
            out.push_back(text.substr(start, i - start));
        }
    }
    return out;
}

}  // namespace

Session::Session(EventBus& bus, SessionConfig config)
    : bus_(bus), config_(std::move(config)) {
    pendingNick_ = config_.nick;
}

// --- inbound --------------------------------------------------------------

void Session::onConnected() {
    registered_ = false;
    nickAttempt_ = 0;
    pendingNick_ = config_.nick;
    network_.reset();

    bus_.publish(ev::Connected{});

    if (!config_.password.empty()) {
        sendCommand("PASS", {config_.password});
    }
    sendCommand("NICK", {pendingNick_});
    sendCommand("USER", {config_.user, "0", "*", config_.realName}, /*trailing=*/true);
}

void Session::onLine(std::string_view line) {
    const ParseResult result = parse(line);
    if (!result.ok()) {
        // A line we cannot parse is still worth surfacing rather than
        // dropping — see the note on ParseError.
        bus_.publish(ev::ServerError{std::string("unparseable line: ") +
                                     std::string(describe(result.error))});
        return;
    }

    // RawIn goes out before interpretation, so a subscriber ahead of us sees
    // the wire form of everything and can halt it.
    if (!bus_.publish(ev::RawIn{result.message})) {
        return;
    }
    handle(result.message);
}

void Session::onDisconnected(std::string reason) {
    registered_ = false;
    network_.reset();
    bus_.publish(ev::Disconnected{std::move(reason)});
}

void Session::handle(const Message& message) {
    const std::string& command = message.command;

    if (command == "PING") {
        handlePing(message);
        return;
    }
    if (command == "ERROR") {
        bus_.publish(ev::ServerError{std::string(message.param(0))});
        return;
    }
    if (command == "JOIN") { handleJoin(message); return; }
    if (command == "PART") { handlePart(message); return; }
    if (command == "KICK") { handleKick(message); return; }
    if (command == "QUIT") { handleQuit(message); return; }
    if (command == "NICK") { handleNick(message); return; }
    if (command == "TOPIC") { handleTopic(message); return; }
    if (command == "MODE") { handleMode(message); return; }
    if (command == "PRIVMSG") { handlePrivmsg(message); return; }
    if (command == "NOTICE") { handleNotice(message); return; }

    if (!message.isNumeric()) {
        return;
    }

    switch (message.numeric()) {
        case 1:   handleWelcome(message); break;
        case 5:   handleISupport(message); break;
        case 332: handleTopicNumeric(message); break;
        case 353: handleNames(message); break;
        case 366: handleEndOfNames(message); break;
        case 433: handleNickInUse(message); break;
        default: break;
    }

    // Every numeric is published, including the ones handled above, so that a
    // status window can show the server's own wording.
    ev::Numeric numeric;
    numeric.code = message.numeric();
    numeric.params = message.params;
    if (!message.params.empty() && message.trailing) {
        numeric.text = message.params.back();
    }
    bus_.publish(numeric);
}

void Session::handlePing(const Message& message) {
    sendCommand("PONG", {std::string(message.param(0))}, /*trailing=*/true);
}

void Session::handleWelcome(const Message& message) {
    registered_ = true;
    network_.setMyNick(std::string(message.param(0)));
    bus_.publish(ev::Registered{network_.myNick()});
}

void Session::handleISupport(const Message& message) {
    network_.isupport().apply(message);
}

void Session::handleNickInUse(const Message& message) {
    (void)message;
    if (registered_) {
        return;  // A /nick that failed, not a registration problem.
    }
    pendingNick_ = nextNickAttempt();
    sendCommand("NICK", {pendingNick_});
}

std::string Session::nextNickAttempt() {
    if (nickAttempt_ < config_.alternativeNicks.size()) {
        return config_.alternativeNicks[nickAttempt_++];
    }
    ++nickAttempt_;
    return pendingNick_ + "_";
}

void Session::handleNames(const Message& message) {
    // :server 353 <me> <=|*|@> <channel> :<names>
    if (message.params.size() < 4) {
        return;
    }
    const std::string channelName(message.param(2));
    const std::string_view names = message.param(3);

    const auto it = std::find_if(namesInFlight_.begin(), namesInFlight_.end(),
                                 [&](const auto& entry) {
                                     return iequals(entry.first, channelName,
                                                    network_.caseMapping());
                                 });
    std::vector<User>& pending =
        it != namesInFlight_.end()
            ? it->second
            : namesInFlight_.emplace_back(channelName, std::vector<User>{}).second;

    for (const std::string_view entry : splitOnSpaces(names)) {
        auto [prefixes, nick] = splitNamesEntry(entry, network_.isupport().prefixes());
        if (nick.empty()) {
            continue;
        }
        User user;
        user.nick = std::move(nick);
        user.prefixes = std::move(prefixes);
        pending.push_back(std::move(user));
    }
}

void Session::handleEndOfNames(const Message& message) {
    if (message.params.size() < 2) {
        return;
    }
    const std::string channelName(message.param(1));

    const auto it = std::find_if(namesInFlight_.begin(), namesInFlight_.end(),
                                 [&](const auto& entry) {
                                     return iequals(entry.first, channelName,
                                                    network_.caseMapping());
                                 });
    if (it == namesInFlight_.end()) {
        return;
    }

    Channel& channel = network_.addChannel(channelName);
    // Rebuilt rather than merged: a repeated /names must not leave members
    // behind who have since left.
    Channel fresh(channel.name());
    fresh.setTopic(channel.topic());
    fresh.setModes(channel.modes());
    for (User& user : it->second) {
        fresh.addUser(std::move(user), network_.caseMapping());
    }
    fresh.sortUsers(network_.isupport().prefixes(), network_.caseMapping());
    channel = std::move(fresh);

    namesInFlight_.erase(it);
    bus_.publish(ev::NamesComplete{channelName});
}

void Session::handleTopicNumeric(const Message& message) {
    // :server 332 <me> <channel> :<topic>
    if (message.params.size() < 3) {
        return;
    }
    const std::string channelName(message.param(1));
    if (Channel* channel = network_.channel(channelName)) {
        channel->setTopic(std::string(message.param(2)));
    }
    bus_.publish(ev::TopicChanged{Prefix{}, channelName, std::string(message.param(2))});
}

void Session::handleJoin(const Message& message) {
    const std::string channelName(message.param(0));
    const bool self = network_.isMe(message.prefix.nick);

    Channel& channel = network_.addChannel(channelName);
    User user;
    user.nick = message.prefix.nick;
    user.user = message.prefix.user;
    user.host = message.prefix.host;
    channel.addUser(std::move(user), network_.caseMapping());

    bus_.publish(ev::Joined{message.prefix, channelName, self});
}

void Session::handlePart(const Message& message) {
    const std::string channelName(message.param(0));
    const std::string reason(message.params.size() > 1 ? message.param(1) : "");
    const bool self = network_.isMe(message.prefix.nick);

    if (self) {
        network_.removeChannel(channelName);
    } else if (Channel* channel = network_.channel(channelName)) {
        channel->removeUser(message.prefix.nick, network_.caseMapping());
    }

    bus_.publish(ev::Parted{message.prefix, channelName, reason, self});
}

void Session::handleKick(const Message& message) {
    // :who KICK <channel> <target> :<reason>
    if (message.params.size() < 2) {
        return;
    }
    const std::string channelName(message.param(0));
    const std::string target(message.param(1));
    const std::string reason(message.params.size() > 2 ? message.param(2) : "");
    const bool self = network_.isMe(target);

    if (self) {
        network_.removeChannel(channelName);
    } else if (Channel* channel = network_.channel(channelName)) {
        channel->removeUser(target, network_.caseMapping());
    }

    bus_.publish(ev::Kicked{message.prefix, channelName, target, reason, self});
}

void Session::handleQuit(const Message& message) {
    const std::string reason(message.params.empty() ? "" : message.param(0));
    std::vector<std::string> affected = network_.removeUserEverywhere(message.prefix.nick);
    bus_.publish(ev::Quit{message.prefix, reason, std::move(affected)});
}

void Session::handleNick(const Message& message) {
    const std::string from = message.prefix.nick;
    const std::string to(message.param(0));
    const bool self = network_.isMe(from);

    network_.renameUserEverywhere(from, to);
    if (self) {
        network_.setMyNick(to);
    }

    bus_.publish(ev::NickChanged{message.prefix, from, to, self});
}

void Session::handleTopic(const Message& message) {
    if (message.params.size() < 2) {
        return;
    }
    const std::string channelName(message.param(0));
    const std::string topic(message.param(1));
    if (Channel* channel = network_.channel(channelName)) {
        channel->setTopic(topic);
    }
    bus_.publish(ev::TopicChanged{message.prefix, channelName, topic});
}

void Session::handleMode(const Message& message) {
    if (message.params.empty()) {
        return;
    }
    const std::string target(message.param(0));

    if (network_.isChannel(target)) {
        if (Channel* channel = network_.channel(target)) {
            applyChannelModes(*channel, message);
        }
    }

    std::vector<std::string> args;
    for (std::size_t i = 2; i < message.params.size(); ++i) {
        args.push_back(message.params[i]);
    }
    bus_.publish(ev::ModesChanged{message.prefix, target, std::string(message.param(1)),
                                  std::move(args)});
}

void Session::applyChannelModes(Channel& channel, const Message& message) {
    const PrefixMap& prefixes = network_.isupport().prefixes();
    const ChanModes& chanModes = network_.isupport().chanModes();
    const std::string_view modes = message.param(1);

    bool adding = true;
    std::size_t nextArg = 2;

    for (const char mode : modes) {
        if (mode == '+') {
            adding = true;
            continue;
        }
        if (mode == '-') {
            adding = false;
            continue;
        }

        // Status modes are the ones that move a prefix on and off a user, and
        // they always consume an argument regardless of direction.
        if (prefixes.isMode(mode)) {
            if (nextArg >= message.params.size()) {
                break;  // Malformed line; stop rather than misassign.
            }
            const std::string& nick = message.params[nextArg++];
            const char prefix = prefixes.prefixForMode(mode);
            if (adding) {
                channel.grantPrefix(nick, prefix, prefixes, network_.caseMapping());
            } else {
                channel.revokePrefix(nick, prefix, network_.caseMapping());
            }
            continue;
        }

        if (chanModes.takesParam(mode, adding)) {
            if (nextArg >= message.params.size()) {
                break;
            }
            ++nextArg;
        }
    }

    channel.sortUsers(prefixes, network_.caseMapping());
}

void Session::handlePrivmsg(const Message& message) {
    if (message.params.size() < 2) {
        return;
    }
    const std::string target(message.param(0));
    const std::string_view text = message.param(1);

    std::string actionText;
    const bool isAction = extractAction(text, actionText);
    const std::string body = isAction ? actionText : std::string(text);

    if (network_.isChannel(target)) {
        bus_.publish(ev::ChannelMessage{message.prefix, target, body, isAction});
    } else {
        bus_.publish(ev::PrivateMessage{message.prefix, body, isAction});
    }
}

void Session::handleNotice(const Message& message) {
    if (message.params.size() < 2) {
        return;
    }
    bus_.publish(ev::NoticeMessage{message.prefix, std::string(message.param(0)),
                                   std::string(message.param(1))});
}

// --- outbound -------------------------------------------------------------

bool Session::send(Message message) {
    return bus_.publish(ev::RawOut{std::move(message)});
}

bool Session::sendCommand(std::string command, std::vector<std::string> params, bool trailing) {
    Message message;
    message.command = std::move(command);
    message.params = std::move(params);
    message.trailing = trailing;
    return send(std::move(message));
}

bool Session::join(std::string_view channel, std::string_view key) {
    std::vector<std::string> params{std::string(channel)};
    if (!key.empty()) {
        params.emplace_back(key);
    }
    return sendCommand("JOIN", std::move(params));
}

bool Session::part(std::string_view channel, std::string_view reason) {
    std::vector<std::string> params{std::string(channel)};
    if (!reason.empty()) {
        params.emplace_back(reason);
        return sendCommand("PART", std::move(params), /*trailing=*/true);
    }
    return sendCommand("PART", std::move(params));
}

bool Session::privmsg(std::string_view target, std::string_view text) {
    return sendCommand("PRIVMSG", {std::string(target), std::string(text)}, /*trailing=*/true);
}

bool Session::notice(std::string_view target, std::string_view text) {
    return sendCommand("NOTICE", {std::string(target), std::string(text)}, /*trailing=*/true);
}

bool Session::action(std::string_view target, std::string_view text) {
    std::string wrapped;
    wrapped.push_back(kCtcpDelimiter);
    wrapped += kActionPrefix;
    wrapped += text;
    wrapped.push_back(kCtcpDelimiter);
    return privmsg(target, wrapped);
}

bool Session::quit(std::string_view reason) {
    if (reason.empty()) {
        return sendCommand("QUIT", {});
    }
    return sendCommand("QUIT", {std::string(reason)}, /*trailing=*/true);
}

}  // namespace mircale
