// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>

#include <cstdint>

#include "miracle/eventbus.h"
#include "miracle/net/connection.h"
#include "miracle/session.h"
#ifdef MIRACLE_HAVE_FISH
#include "miracle/fishmodule.h"
#endif

namespace miracle::gui {

/// One network: its own event bus, the session that speaks the protocol on it,
/// and the connection that owns its socket — the single-connection trio the
/// client was built around, now bundled so the window can hold more than one.
///
/// Each network gets its own bus rather than a shared one carrying a network
/// tag on every event: the network an event belongs to is simply the bundle
/// whose bus delivered it, which the window learns by observing each bus with
/// a closure that remembers which bundle it is watching.
///
/// Non-copyable and non-movable: the session and connection hold references
/// into the members beside them, so a ServerConnection must stay put. Hold it
/// through a unique_ptr.
class ServerConnection {
public:
    explicit ServerConnection(SessionConfig config)
        : session_(bus_, std::move(config)), connection_(bus_, session_) {}

#ifdef MIRACLE_HAVE_FISH
    /// The FiSH module, when it is loaded into this session.
    [[nodiscard]] FishModule* fish() const { return session_.module<FishModule>(); }

    /// Loads or unloads FiSH. Unloading forgets the keys in the session (they
    /// stay in the settings) so that loading again reads them afresh.
    void setFishEnabled(bool enabled) {
        if (!enabled) {
            session_.removeModule(FishModule::kName);
            fishLoadedFor.clear();
            return;
        }
        if (fish() != nullptr) {
            return;
        }
        // IVs and DH1080 keys: the operating system's CSPRNG.
        session_.addModule(std::make_shared<FishModule>(
            session_, [](std::uint8_t* data, std::size_t size) {
                for (std::size_t i = 0; i < size; ++i) {
                    data[i] = static_cast<std::uint8_t>(QRandomGenerator::system()->generate());
                }
            }));
    }
#endif

    ServerConnection(const ServerConnection&) = delete;
    ServerConnection& operator=(const ServerConnection&) = delete;

    [[nodiscard]] EventBus& bus() noexcept { return bus_; }
    [[nodiscard]] Session& session() noexcept { return session_; }
    [[nodiscard]] net::Connection& connection() noexcept { return connection_; }

    /// What the window shows for this network in its tree and title — the
    /// network's announced name once known, otherwise the host it dialled.
    /// The token is the window's bus subscription, kept here so it can be
    /// cancelled when the network goes away.
    QString displayName;
    EventBus::Token token = 0;

    /// Where this network last dialled, so the set of open networks can be
    /// written out on close and dialled again on the next launch.
    QString host;
    std::uint16_t port = 6697;
    bool tls = true;

    /// Reconnection state. `userQuit` is set when the drop was asked for — a
    /// /disconnect, /quit, or the app closing — so the automatic reconnect
    /// knows to stay down. `reconnectAttempts` grows the backoff and resets
    /// once the network registers again.
    bool userQuit = false;
    /// An IRC operator on this network, until a -o or the connection ends.
    bool oper = false;

    /// Someone who asked for op with the operit word, while the WHOIS that
    /// says whether they are an IRC operator is out.
    struct OperitAsk {
        QString nick;
        QStringList channels;  ///< Where they asked; usually one.
        bool isOper = false;   ///< A 313 came back for them.
    };
    QList<OperitAsk> operitAsks;
    int reconnectAttempts = 0;

    /// The network this connection is expected to reach, as it called itself
    /// when the session was saved. Empty when there is nothing to check
    /// against — a fresh connect, or a network that never announced a name.
    /// Guards the restored joins: see MainWindow's Registered handler.
    QString expectedNetwork;

    /// The network whose FiSH keys are loaded into the session: its announced
    /// name once known, the host before that. Keys are kept per network, so
    /// "#chan" on one is not "#chan" on another.
    QString fishLoadedFor;

    /// Channels to join once this network finishes registering. Per-network,
    /// because several networks can be registering at once on startup — a
    /// single shared list would let the first to register swallow them all.
    QStringList pendingJoins;

    /// The channels this network is on, as far as the user is concerned —
    /// added by our own JOIN, removed by our own PART or KICK, and, unlike the
    /// session's channel list, kept through a dropped connection. It is what a
    /// reconnect rejoins and what the saved session records.
    QStringList channels;

    /// Commands to run once this network finishes registering — the server
    /// list's "perform", e.g. identifying to services. Run after the joins.
    QStringList perform;

private:
    EventBus bus_;
    Session session_;
    net::Connection connection_;
};

}  // namespace miracle::gui
