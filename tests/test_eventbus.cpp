// SPDX-License-Identifier: GPL-3.0-or-later

// The event bus. The halting and priority behaviour here is what the
// scripting engine will hook into in F5, so it is pinned now rather than
// discovered later.

#include "mircale/eventbus.h"
#include "support.h"

using mircale::EventBus;
using mircale::Propagation;

namespace {

mircale::Event someEvent() {
    return mircale::ev::Connected{};
}

}  // namespace

TEST(delivers_to_every_subscriber) {
    EventBus bus;
    int a = 0;
    int b = 0;
    bus.observe([&](const mircale::Event&) { ++a; });
    bus.observe([&](const mircale::Event&) { ++b; });

    CHECK(bus.publish(someEvent()));
    CHECK_EQ(a, 1);
    CHECK_EQ(b, 1);
    CHECK_EQ(bus.subscriberCount(), std::size_t{2});
}

TEST(lower_priority_runs_first) {
    EventBus bus;
    std::vector<std::string> order;
    bus.observe([&](const mircale::Event&) { order.emplace_back("transport"); },
                EventBus::kTransportPriority);
    bus.observe([&](const mircale::Event&) { order.emplace_back("default"); });
    bus.observe([&](const mircale::Event&) { order.emplace_back("script"); },
                EventBus::kScriptPriority);

    bus.publish(someEvent());
    CHECK_EQ(order, Params{"script", "default", "transport"});
}

TEST(equal_priorities_keep_registration_order) {
    EventBus bus;
    std::vector<std::string> order;
    bus.observe([&](const mircale::Event&) { order.emplace_back("first"); });
    bus.observe([&](const mircale::Event&) { order.emplace_back("second"); });
    bus.observe([&](const mircale::Event&) { order.emplace_back("third"); });

    bus.publish(someEvent());
    CHECK_EQ(order, Params{"first", "second", "third"});
}

TEST(halting_stops_delivery_to_later_handlers) {
    // This is the mechanism behind /halt: a script sitting ahead of the
    // transport can stop an outbound message from ever reaching the wire.
    EventBus bus;
    bool transportSaw = false;

    bus.subscribe([&](const mircale::Event&) { return Propagation::Halt; },
                  EventBus::kScriptPriority);
    bus.observe([&](const mircale::Event&) { transportSaw = true; },
                EventBus::kTransportPriority);

    CHECK(!bus.publish(someEvent()));
    CHECK(!transportSaw);
}

TEST(publish_reports_whether_the_event_survived) {
    EventBus bus;
    CHECK(bus.publish(someEvent()));  // no subscribers at all

    const EventBus::Token token =
        bus.subscribe([](const mircale::Event&) { return Propagation::Halt; });
    CHECK(!bus.publish(someEvent()));

    CHECK(bus.unsubscribe(token));
    CHECK(bus.publish(someEvent()));
}

TEST(unsubscribe_removes_exactly_one_handler) {
    EventBus bus;
    int a = 0;
    int b = 0;
    const EventBus::Token tokenA = bus.observe([&](const mircale::Event&) { ++a; });
    bus.observe([&](const mircale::Event&) { ++b; });

    CHECK(bus.unsubscribe(tokenA));
    CHECK(!bus.unsubscribe(tokenA));  // already gone
    CHECK(!bus.unsubscribe(99999));   // never existed

    bus.publish(someEvent());
    CHECK_EQ(a, 0);
    CHECK_EQ(b, 1);
    CHECK_EQ(bus.subscriberCount(), std::size_t{1});
}

TEST(a_handler_may_unsubscribe_itself_mid_dispatch) {
    // Erasing during iteration would invalidate the traversal, so the bus
    // tombstones instead. A one-shot handler is a normal thing to want.
    EventBus bus;
    int calls = 0;
    int other = 0;
    EventBus::Token token = 0;
    token = bus.observe([&](const mircale::Event&) {
        ++calls;
        bus.unsubscribe(token);
    });
    bus.observe([&](const mircale::Event&) { ++other; });

    bus.publish(someEvent());
    bus.publish(someEvent());

    CHECK_EQ(calls, 1);
    CHECK_EQ(other, 2);
    CHECK_EQ(bus.subscriberCount(), std::size_t{1});
}

TEST(a_handler_may_unsubscribe_another_mid_dispatch) {
    EventBus bus;
    int victim = 0;
    EventBus::Token victimToken = 0;
    victimToken = bus.observe([&](const mircale::Event&) { ++victim; },
                              EventBus::kTransportPriority);
    bus.observe([&](const mircale::Event&) { bus.unsubscribe(victimToken); },
                EventBus::kScriptPriority);

    bus.publish(someEvent());
    // The victim was removed before the dispatch reached it.
    CHECK_EQ(victim, 0);
}

TEST(a_handler_subscribing_mid_dispatch_waits_for_the_next_event) {
    EventBus bus;
    int added = 0;
    bool done = false;
    bus.observe([&](const mircale::Event&) {
        if (done) {
            return;
        }
        done = true;
        bus.observe([&](const mircale::Event&) { ++added; });
    });

    bus.publish(someEvent());
    CHECK_EQ(added, 0);  // not delivered the event that created it
    bus.publish(someEvent());
    CHECK_EQ(added, 1);
}

TEST(a_handler_may_publish_from_inside_a_handler) {
    EventBus bus;
    int outer = 0;
    int inner = 0;
    bool reentered = false;

    bus.observe([&](const mircale::Event& event) {
        if (std::holds_alternative<mircale::ev::Connected>(event)) {
            ++outer;
            if (!reentered) {
                reentered = true;
                bus.publish(mircale::ev::Disconnected{"nested"});
            }
        } else {
            ++inner;
        }
    });

    bus.publish(someEvent());
    CHECK_EQ(outer, 1);
    CHECK_EQ(inner, 1);
}

TEST(observers_never_halt) {
    EventBus bus;
    bool later = false;
    bus.observe([](const mircale::Event&) {}, EventBus::kScriptPriority);
    bus.observe([&](const mircale::Event&) { later = true; },
                EventBus::kTransportPriority);

    CHECK(bus.publish(someEvent()));
    CHECK(later);
}
