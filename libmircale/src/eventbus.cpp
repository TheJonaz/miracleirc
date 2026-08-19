// SPDX-License-Identifier: GPL-3.0-or-later

#include "mircale/eventbus.h"

#include <algorithm>

namespace mircale {

EventBus::Token EventBus::subscribe(Handler handler, int priority) {
    const Token token = nextToken_++;

    Entry entry;
    entry.token = token;
    entry.priority = priority;
    entry.sequence = nextSequence_++;
    entry.handler = std::move(handler);

    // Insert in priority order rather than sorting on every publish. The
    // upper_bound keeps equal priorities in registration order.
    const auto position = std::upper_bound(
        entries_.begin(), entries_.end(), entry, [](const Entry& a, const Entry& b) {
            return a.priority != b.priority ? a.priority < b.priority : a.sequence < b.sequence;
        });
    entries_.insert(position, std::move(entry));
    return token;
}

EventBus::Token EventBus::observe(std::function<void(const Event&)> handler, int priority) {
    return subscribe(
        [fn = std::move(handler)](const Event& event) {
            fn(event);
            return Propagation::Continue;
        },
        priority);
}

bool EventBus::unsubscribe(Token token) {
    const auto it = std::find_if(entries_.begin(), entries_.end(),
                                 [token](const Entry& e) { return e.token == token && e.alive; });
    if (it == entries_.end()) {
        return false;
    }

    // Tombstone rather than erase: a handler may remove itself mid-dispatch,
    // and erasing would invalidate the iteration underneath us.
    it->alive = false;
    if (dispatchDepth_ > 0) {
        needsCompaction_ = true;
    } else {
        compact();
    }
    return true;
}

bool EventBus::publish(const Event& event) {
    ++dispatchDepth_;
    bool halted = false;

    // Index-based, because a handler may subscribe during dispatch and grow
    // the vector. New handlers are not delivered this event: the snapshot of
    // the size is taken up front.
    const std::size_t count = entries_.size();
    for (std::size_t i = 0; i < count && i < entries_.size(); ++i) {
        if (!entries_[i].alive) {
            continue;
        }
        // Copied because the handler may unsubscribe itself, and the entry it
        // lives in could be compacted away the moment dispatch unwinds.
        Handler handler = entries_[i].handler;
        if (handler(event) == Propagation::Halt) {
            halted = true;
            break;
        }
    }

    --dispatchDepth_;
    if (dispatchDepth_ == 0 && needsCompaction_) {
        compact();
    }
    return !halted;
}

void EventBus::compact() {
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [](const Entry& e) { return !e.alive; }),
                   entries_.end());
    needsCompaction_ = false;
}

std::size_t EventBus::subscriberCount() const noexcept {
    return static_cast<std::size_t>(
        std::count_if(entries_.begin(), entries_.end(), [](const Entry& e) { return e.alive; }));
}

}  // namespace mircale
