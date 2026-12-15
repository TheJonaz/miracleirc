// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "miracle/fish.h"
#include "miracle/session.h"

namespace miracle {

/// FiSH encryption as a session module.
///
/// With a key set for a channel or a nick, what the session sends there —
/// PRIVMSG, NOTICE, actions and TOPIC — goes out encrypted, and what arrives
/// from there in FiSH form is decrypted before anything else sees it, so
/// events, highlights and scripts all get the plain text. A line that starts
/// with "+p " is sent as it is, without the prefix. DH1080 key exchanges
/// arriving as notices are answered here and never shown.
///
/// A session without this module knows nothing of FiSH: ciphertext arrives
/// and is shown as the "+OK ..." it is.
class FishModule final : public SessionModule {
public:
    /// Fills a buffer with random bytes: the CBC IVs and DH1080 private keys.
    /// Without one the module refuses to send in CBC or start an exchange,
    /// rather than encrypt with something predictable.
    using RandomSource = std::function<void(std::uint8_t* data, std::size_t size)>;

    static constexpr std::string_view kName = "fish";

    explicit FishModule(Session& session, RandomSource random = {});

    [[nodiscard]] std::string_view name() const override { return kName; }

    std::optional<std::vector<Message>> outgoing(Session& session,
                                                 const Message& message) override;
    Inbound incoming(Session& session, Message& message) override;

    void setRandomSource(RandomSource source) { random_ = std::move(source); }

    struct Entry {
        std::string target;  ///< As it was set, for showing.
        fish::Key key;
    };

    void setKey(std::string_view target, fish::Key key);
    bool removeKey(std::string_view target);
    [[nodiscard]] const fish::Key* key(std::string_view target) const;
    /// Every key, keyed by the case-folded target.
    [[nodiscard]] const std::map<std::string, Entry>& keys() const noexcept { return keys_; }

    /// Sends DH1080_INIT to a nick. The key is set, and FishKeyExchanged
    /// published, when their DH1080_FINISH arrives. False without a random
    /// source or for a channel, where DH1080 means nothing.
    bool startKeyExchange(std::string_view nick, bool cbc = true);

private:
    [[nodiscard]] std::string fold(std::string_view target) const;
    bool decrypt(Message& message) const;
    void handleKeyExchange(const std::string& nick, const fish::KeyExchangeMessage& exchange);

    Session& session_;
    RandomSource random_;
    std::map<std::string, Entry> keys_;
    /// Our half of exchanges we started, by folded nick, until FINISH comes.
    std::map<std::string, std::pair<std::unique_ptr<fish::Dh1080>, bool>> pending_;
};

}  // namespace miracle
