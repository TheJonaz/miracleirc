// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/fishmodule.h"

#include <array>

#include "miracle/casemap.h"

namespace miracle {

namespace {

constexpr char kCtcpDelimiter = '\001';
constexpr std::string_view kActionPrefix = "ACTION ";

std::string actionOpen() {
    return std::string(1, kCtcpDelimiter) + std::string(kActionPrefix);
}

}  // namespace

FishModule::FishModule(Session& session, RandomSource random)
    : session_(session), random_(std::move(random)) {}

std::string FishModule::fold(std::string_view target) const {
    return miracle::fold(target, session_.network().caseMapping());
}

void FishModule::setKey(std::string_view target, fish::Key key) {
    keys_[fold(target)] = Entry{std::string(target), std::move(key)};
}

bool FishModule::removeKey(std::string_view target) {
    return keys_.erase(fold(target)) > 0;
}

const fish::Key* FishModule::key(std::string_view target) const {
    const auto it = keys_.find(fold(target));
    return it == keys_.end() ? nullptr : &it->second.key;
}

std::optional<std::vector<Message>> FishModule::outgoing(Session& session,
                                                         const Message& message) {
    if (message.command != "PRIVMSG" && message.command != "NOTICE" &&
        message.command != "TOPIC") {
        return std::nullopt;
    }
    if (message.params.size() != 2 || message.params[1].empty()) {
        return std::nullopt;  // a bare TOPIC asks; it says nothing to encrypt
    }
    const fish::Key* k = key(message.params[0]);
    if (k == nullptr) {
        return std::nullopt;
    }
    const std::string& text = message.params[1];

    // "+p " says: this one in the clear. FiSH-irssi's convention.
    if (text.size() > 3 && text[0] == '+' && (text[1] == 'p' || text[1] == 'P') && text[2] == ' ') {
        Message plain = message;
        plain.params[1] = text.substr(3);
        return std::vector<Message>{std::move(plain)};
    }
    // Already ciphertext, a key exchange, or a CTCP other than ACTION: as is.
    if (fish::isEncrypted(text) || text.rfind("DH1080_", 0) == 0) {
        return std::nullopt;
    }
    std::string body = text;
    bool action = false;
    if (body.front() == kCtcpDelimiter) {
        if (body.rfind(actionOpen(), 0) != 0) {
            return std::nullopt;
        }
        action = true;
        body = body.substr(actionOpen().size());
        if (!body.empty() && body.back() == kCtcpDelimiter) {
            body.pop_back();
        }
    }

    if (k->cbc && !random_) {
        session.bus().publish(ev::ServerError{
            "not sent: no random source to encrypt with for " + std::string(message.param(0))});
        return std::vector<Message>{};
    }
    std::vector<std::string> pieces = fish::split(body, fish::kMaxPlainBytes);
    if (message.command == "TOPIC") {
        pieces.resize(1);  // a topic is one line; the server cuts the rest anyway
    }
    std::vector<Message> lines;
    for (const std::string& piece : pieces) {
        std::array<std::uint8_t, 8> iv{};
        if (k->cbc) {
            random_(iv.data(), iv.size());
        }
        std::string wire = fish::encrypt(*k, piece, iv);
        if (action) {
            wire = actionOpen() + wire + kCtcpDelimiter;
        }
        Message line = message;
        line.params[1] = std::move(wire);
        lines.push_back(std::move(line));
    }
    return lines;
}

SessionModule::Inbound FishModule::incoming(Session& session, Message& message) {
    // A key exchange is a NOTICE sent to us, never to a channel. It is
    // carried out here and not shown: the public keys are noise to a reader.
    if (message.command == "NOTICE" && message.params.size() >= 2 &&
        !message.prefix.nick.empty() && !session.network().isChannel(message.param(0))) {
        if (const auto exchange = fish::parseKeyExchange(message.param(1))) {
            handleKeyExchange(message.prefix.nick, *exchange);
            return Inbound::Consumed;
        }
    }
    return decrypt(message) ? Inbound::Decrypted : Inbound::Pass;
}

bool FishModule::decrypt(Message& message) const {
    if (keys_.empty()) {
        return false;
    }
    std::size_t textIndex = 0;
    std::string keyTarget;
    if ((message.command == "PRIVMSG" || message.command == "NOTICE") &&
        message.params.size() >= 2) {
        textIndex = 1;
        // A channel's key for a channel line; the sender's for a private one.
        keyTarget = session_.network().isChannel(message.params[0]) ? message.params[0]
                                                                    : message.prefix.nick;
    } else if (message.command == "TOPIC" && message.params.size() >= 2) {
        textIndex = 1;
        keyTarget = message.params[0];
    } else if (message.command == "332" && message.params.size() >= 3) {
        textIndex = 2;
        keyTarget = message.params[1];
    } else {
        return false;
    }
    const fish::Key* k = key(keyTarget);
    if (k == nullptr) {
        return false;
    }

    std::string& text = message.params[textIndex];
    const std::string open = actionOpen();
    if (text.rfind(open, 0) == 0) {
        std::string inner = text.substr(open.size());
        if (!inner.empty() && inner.back() == kCtcpDelimiter) {
            inner.pop_back();
        }
        if (const auto plain = fish::decrypt(k->secret, inner)) {
            text = open + *plain + kCtcpDelimiter;
            return true;
        }
        return false;
    }
    if (const auto plain = fish::decrypt(k->secret, text)) {
        text = *plain;
        // Some clients encrypt the whole CTCP; the closing \001 may be gone.
        if (text.rfind(open, 0) == 0 && text.back() != kCtcpDelimiter) {
            text.push_back(kCtcpDelimiter);
        }
        return true;
    }
    return false;
}

bool FishModule::startKeyExchange(std::string_view nick, bool cbc) {
    if (!random_ || nick.empty() || session_.network().isChannel(nick)) {
        return false;
    }
    std::vector<std::uint8_t> secret(135);
    random_(secret.data(), secret.size());
    auto ours = std::make_unique<fish::Dh1080>(secret);
    const std::string line = fish::formatKeyExchange({true, ours->publicKey(), cbc});
    pending_[fold(nick)] = {std::move(ours), cbc};
    return session_.notice(nick, line);
}

void FishModule::handleKeyExchange(const std::string& nick,
                                   const fish::KeyExchangeMessage& exchange) {
    EventBus& bus = session_.bus();
    if (exchange.init) {
        if (!random_) {
            bus.publish(ev::FishKeyExchangeFailed{nick, "no random source"});
            return;
        }
        std::vector<std::uint8_t> secret(135);
        random_(secret.data(), secret.size());
        const fish::Dh1080 ours(secret);
        const auto shared = ours.sharedKey(exchange.publicKey);
        if (!shared) {
            bus.publish(ev::FishKeyExchangeFailed{nick, "their public key is not valid"});
            return;
        }
        session_.notice(nick, fish::formatKeyExchange({false, ours.publicKey(), exchange.cbc}));
        fish::Key k{*shared, exchange.cbc};
        setKey(nick, k);
        bus.publish(ev::FishKeyExchanged{nick, std::move(k), false});
        return;
    }

    const auto found = pending_.find(fold(nick));
    if (found == pending_.end()) {
        bus.publish(ev::FishKeyExchangeFailed{nick, "a DH1080_FINISH nobody asked for"});
        return;
    }
    const auto shared = found->second.first->sharedKey(exchange.publicKey);
    pending_.erase(found);
    if (!shared) {
        bus.publish(ev::FishKeyExchangeFailed{nick, "their public key is not valid"});
        return;
    }
    fish::Key k{*shared, exchange.cbc};
    setKey(nick, k);
    bus.publish(ev::FishKeyExchanged{nick, std::move(k), true});
}

}  // namespace miracle
