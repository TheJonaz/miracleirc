// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "mircale/events.h"

namespace mircale {

/// What a handler tells the bus to do next.
enum class Propagation {
    /// Deliver to the remaining handlers.
    Continue,
    /// Stop here. Handlers at later priorities never see this event.
    Halt,
};

/// The single channel every event travels on, inbound and outbound alike.
///
/// Two properties make this worth having rather than wiring components
/// directly to each other:
///
/// **Symmetry.** Outbound commands are published here too, so the transport
/// is an ordinary subscriber rather than a privileged destination. Nothing
/// has a private path to the socket.
///
/// **Interception.** Handlers run in priority order and any of them can Halt
/// the event, which stops delivery to everything further down. Placing the
/// script engine ahead of the transport is therefore all it takes to let a
/// script rewrite or suppress an outgoing command — the mechanism mIRC
/// exposes as /halt. Without this the scripting phase would require rebuilding
/// every component that touches the network.
///
/// Delivery is synchronous. Handlers may subscribe, unsubscribe and publish
/// while an event is being dispatched; changes take effect for the next
/// event, never mid-dispatch.
class EventBus {
public:
    using Handler = std::function<Propagation(const Event&)>;
    using Token = std::uint64_t;

    /// Ahead of everything, so a script sees an event before it has any
    /// effect and can still suppress it.
    static constexpr int kScriptPriority = -1000;
    /// Ordinary observers: session bookkeeping, logging, the interface.
    static constexpr int kDefaultPriority = 0;
    /// The transport, which must run last so that anything earlier has had
    /// its chance to halt an outbound message before it reaches the wire.
    static constexpr int kTransportPriority = 1000;

    /// Registers `handler`. Lower priorities run first; handlers registered
    /// at the same priority run in registration order.
    Token subscribe(Handler handler, int priority = kDefaultPriority);

    /// Convenience for handlers that only observe and never halt.
    Token observe(std::function<void(const Event&)> handler,
                  int priority = kDefaultPriority);

    /// Removes a handler. Returns false if the token was already removed.
    /// Safe to call from inside a handler, including on itself.
    bool unsubscribe(Token token);

    /// Delivers `event` to every live handler in priority order, stopping
    /// early if one returns Halt. Returns false if the event was halted.
    bool publish(const Event& event);

    [[nodiscard]] std::size_t subscriberCount() const noexcept;

private:
    struct Entry {
        Token token = 0;
        int priority = kDefaultPriority;
        std::uint64_t sequence = 0;  ///< Ties priorities back to registration order.
        Handler handler;
        bool alive = true;
    };

    void compact();

    std::vector<Entry> entries_;
    Token nextToken_ = 1;
    std::uint64_t nextSequence_ = 0;
    int dispatchDepth_ = 0;
    bool needsCompaction_ = false;
};

}  // namespace mircale
