// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/events.h"

#include "miracle/parser.h"

namespace miracle::ev {
namespace {

std::string source(const Prefix& prefix) {
    return prefix.empty() ? std::string("*") : prefix.nick;
}

}  // namespace

std::string describe(const Event& event) {
    return std::visit(
        [](const auto& e) -> std::string {
            using T = std::decay_t<decltype(e)>;

            if constexpr (std::is_same_v<T, Connecting>) {
                return "connecting to " + e.host + ':' + std::to_string(e.port) +
                       (e.tls ? " (tls)" : "");
            } else if constexpr (std::is_same_v<T, Connected>) {
                return "connected";
            } else if constexpr (std::is_same_v<T, Registered>) {
                return "registered as " + e.nick;
            } else if constexpr (std::is_same_v<T, Disconnected>) {
                return "disconnected: " + e.reason;
            } else if constexpr (std::is_same_v<T, RawIn>) {
                return "<< " + serialize(e.message);
            } else if constexpr (std::is_same_v<T, RawOut>) {
                return ">> " + serialize(e.message);
            } else if constexpr (std::is_same_v<T, ChannelMessage>) {
                return e.action ? e.channel + " * " + source(e.from) + ' ' + e.text
                                : e.channel + " <" + source(e.from) + "> " + e.text;
            } else if constexpr (std::is_same_v<T, PrivateMessage>) {
                return e.action ? "* " + source(e.from) + ' ' + e.text
                                : "*" + source(e.from) + "* " + e.text;
            } else if constexpr (std::is_same_v<T, NoticeMessage>) {
                return "-" + source(e.from) + "- " + e.text;
            } else if constexpr (std::is_same_v<T, Joined>) {
                return source(e.who) + " joined " + e.channel;
            } else if constexpr (std::is_same_v<T, Parted>) {
                return source(e.who) + " left " + e.channel +
                       (e.reason.empty() ? "" : " (" + e.reason + ')');
            } else if constexpr (std::is_same_v<T, Kicked>) {
                return e.who + " was kicked from " + e.channel + " by " + source(e.by) +
                       (e.reason.empty() ? "" : " (" + e.reason + ')');
            } else if constexpr (std::is_same_v<T, Quit>) {
                return source(e.who) + " quit" +
                       (e.reason.empty() ? "" : " (" + e.reason + ')');
            } else if constexpr (std::is_same_v<T, NickChanged>) {
                return e.from + " is now known as " + e.to;
            } else if constexpr (std::is_same_v<T, TopicChanged>) {
                return e.channel + " topic: " + e.topic;
            } else if constexpr (std::is_same_v<T, ModesChanged>) {
                std::string out = source(e.who) + " set " + e.target + ' ' + e.modes;
                for (const std::string& arg : e.args) {
                    out += ' ' + arg;
                }
                return out;
            } else if constexpr (std::is_same_v<T, NamesComplete>) {
                return "names complete for " + e.channel;
            } else if constexpr (std::is_same_v<T, Numeric>) {
                return std::to_string(e.code) + ' ' + e.text;
            } else if constexpr (std::is_same_v<T, CapabilitiesChanged>) {
                std::string out = "capabilities:";
                if (e.enabled.empty()) {
                    return out + " none";
                }
                for (const std::string& name : e.enabled) {
                    out += ' ' + name;
                }
                return out;
            } else if constexpr (std::is_same_v<T, CtcpRequest>) {
                return "[ctcp] " + source(e.from) + " " + e.command +
                       (e.args.empty() ? "" : " " + e.args);
            } else if constexpr (std::is_same_v<T, CtcpReply>) {
                return "[ctcp reply] " + source(e.from) + " " + e.command +
                       (e.args.empty() ? "" : " " + e.args);
            } else if constexpr (std::is_same_v<T, ServerError>) {
                return "server error: " + e.text;
            } else if constexpr (std::is_same_v<T, FishKeyExchanged>) {
                return "[fish] key exchanged with " + e.nick + (e.key.cbc ? " (cbc)" : " (ecb)");
            } else if constexpr (std::is_same_v<T, FishKeyExchangeFailed>) {
                return "[fish] key exchange with " + e.nick + " failed: " + e.reason;
            } else {
                return "unknown event";
            }
        },
        event);
}

}  // namespace miracle::ev
