// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/session.h"

#include <algorithm>

#include "miracle/parser.h"

namespace miracle {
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

/// One entry of a NAMES reply, taken apart.
struct NamesEntry {
    std::string prefixes;
    std::string nick;
    std::string user;  ///< Empty unless userhost-in-names is in force.
    std::string host;  ///< Likewise.
};

/// Splits a NAMES entry into its parts.
///
/// The leading run of prefix characters is consumed rather than a single one,
/// which is what makes multi-prefix work: "@+nick" keeps both marks instead of
/// reporting only the strongest.
///
/// With userhost-in-names negotiated the entry carries a full "nick!user@host"
/// instead of a bare nick, so it is split here. Without the capability the
/// separators are simply absent and the nick is the whole of what is left —
/// a nick cannot contain '!' or '@', so there is nothing to guess at.
NamesEntry splitNamesEntry(std::string_view entry, const PrefixMap& prefixes) {
    std::size_t i = 0;
    while (i < entry.size() && prefixes.isPrefix(entry[i])) {
        ++i;
    }

    NamesEntry out;
    out.prefixes = std::string(entry.substr(0, i));

    const std::string_view rest = entry.substr(i);
    const std::size_t bang = rest.find('!');
    if (bang == std::string_view::npos) {
        out.nick = std::string(rest);
        return out;
    }

    out.nick = std::string(rest.substr(0, bang));
    const std::string_view userhost = rest.substr(bang + 1);
    const std::size_t at = userhost.find('@');
    if (at == std::string_view::npos) {
        out.user = std::string(userhost);
        return out;
    }
    out.user = std::string(userhost.substr(0, at));
    out.host = std::string(userhost.substr(at + 1));
    return out;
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

    capNegotiating_ = true;
    capOffered_.clear();
    capEnabled_.clear();
    capRequests_ = 0;

    bus_.publish(ev::Connected{});

    // CAP LS goes first. A server that speaks it suspends registration until
    // CAP END; one that does not simply ignores the line and registers on the
    // NICK and USER below, so this is safe to send unconditionally.
    sendCommand("CAP", {"LS", "302"});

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
    if (command == "CAP") { handleCap(message); return; }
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

const std::vector<std::string>& Session::wantedCapabilities() {
    static const std::vector<std::string> wanted = {
        // NAMES and WHO report every prefix a user holds, not just the
        // strongest. splitNamesEntry already consumes a run of them, so this
        // one costs nothing beyond asking.
        "multi-prefix",
        // NAMES carries nick!user@host, which fills in User::user and
        // User::host that a bare NAMES leaves empty.
        "userhost-in-names",
        // Lets the server tell us about capabilities appearing and vanishing
        // mid-session; handleCap answers NEW and DEL, so this is honest.
        "cap-notify",
    };
    return wanted;
}

void Session::handleCap(const Message& message) {
    // :server CAP <target> <subcommand> [*] :<capabilities>
    //
    // The target is '*' before registration completes, since the server does
    // not yet know what to call us. It is not worth checking.
    if (message.params.size() < 2) {
        return;
    }
    const std::string_view sub = message.param(1);

    // A multiline LS puts a literal '*' between the subcommand and the list,
    // so where the list sits depends on whether more lines are coming.
    bool more = false;
    std::string_view list;
    if (message.params.size() >= 4 && message.param(2) == "*") {
        more = true;
        list = message.param(3);
    } else if (message.params.size() >= 3) {
        list = message.param(2);
    }

    if (sub == "LS") {
        for (const std::string_view token : splitOnSpaces(list)) {
            // "sasl=PLAIN,EXTERNAL" advertises a value. The name before the
            // '=' is the handle; the value is for capabilities that take one.
            capOffered_.emplace_back(token.substr(0, token.find('=')));
        }
        if (more) {
            return;
        }
        std::vector<std::string> ask;
        for (const std::string& want : wantedCapabilities()) {
            if (std::find(capOffered_.begin(), capOffered_.end(), want) != capOffered_.end()) {
                ask.push_back(want);
            }
        }
        requestCapabilities(ask);
        return;
    }

    if (sub == "ACK") {
        for (const std::string_view token : splitOnSpaces(list)) {
            // A leading '-' in an ACK is the server confirming a capability
            // has been switched off, not the name of one switched on.
            if (!token.empty() && token.front() == '-') {
                const std::string_view name = token.substr(1);
                std::erase(capEnabled_, std::string(name));
                continue;
            }
            if (std::find(capEnabled_.begin(), capEnabled_.end(), token) == capEnabled_.end()) {
                capEnabled_.emplace_back(token);
            }
        }
        bus_.publish(ev::CapabilitiesChanged{capEnabled_});
        if (capRequests_ > 0) {
            --capRequests_;
        }
        if (capRequests_ == 0) {
            endCapNegotiation();
        }
        return;
    }

    if (sub == "NAK") {
        // Nothing to record: a NAK is all-or-nothing for the request it
        // answers, and we simply do without.
        if (capRequests_ > 0) {
            --capRequests_;
        }
        if (capRequests_ == 0) {
            endCapNegotiation();
        }
        return;
    }

    if (sub == "NEW") {
        std::vector<std::string> ask;
        for (const std::string_view token : splitOnSpaces(list)) {
            const std::string name(token.substr(0, token.find('=')));
            const bool want = std::find(wantedCapabilities().begin(),
                                        wantedCapabilities().end(),
                                        name) != wantedCapabilities().end();
            const bool have =
                std::find(capEnabled_.begin(), capEnabled_.end(), name) != capEnabled_.end();
            if (want && !have) {
                ask.push_back(name);
            }
        }
        if (!ask.empty()) {
            requestCapabilities(ask);
        }
        return;
    }

    if (sub == "DEL") {
        for (const std::string_view token : splitOnSpaces(list)) {
            std::erase(capEnabled_, std::string(token.substr(0, token.find('='))));
        }
        bus_.publish(ev::CapabilitiesChanged{capEnabled_});
        return;
    }

    if (sub == "LIST") {
        capEnabled_.clear();
        for (const std::string_view token : splitOnSpaces(list)) {
            capEnabled_.emplace_back(token);
        }
        if (!more) {
            bus_.publish(ev::CapabilitiesChanged{capEnabled_});
        }
    }
}

void Session::requestCapabilities(const std::vector<std::string>& wanted) {
    if (wanted.empty()) {
        endCapNegotiation();
        return;
    }
    std::string list;
    for (const std::string& name : wanted) {
        if (!list.empty()) {
            list += ' ';
        }
        list += name;
    }
    ++capRequests_;
    sendCommand("CAP", {"REQ", list}, /*trailing=*/true);
}

void Session::endCapNegotiation() {
    if (!capNegotiating_) {
        return;
    }
    capNegotiating_ = false;
    sendCommand("CAP", {"END"});
}

void Session::handlePing(const Message& message) {
    sendCommand("PONG", {std::string(message.param(0))}, /*trailing=*/true);
}

void Session::handleWelcome(const Message& message) {
    // Registration is over whatever happened to the negotiation: a server that
    // ignored CAP entirely gets us here without ever answering it, and a later
    // CAP END would then be a stray command.
    capNegotiating_ = false;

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
        NamesEntry parsed = splitNamesEntry(entry, network_.isupport().prefixes());
        if (parsed.nick.empty()) {
            continue;
        }
        User user;
        user.nick = std::move(parsed.nick);
        user.user = std::move(parsed.user);
        user.host = std::move(parsed.host);
        user.prefixes = std::move(parsed.prefixes);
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

}  // namespace miracle
