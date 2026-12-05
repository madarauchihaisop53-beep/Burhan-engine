// Independent Session-5 probe: does EventBus tear down a subscriber's object
// during EngineShutdownEvent dispatch while later snapshot entries still call
// captures that reference it?
// Scenario is the documented engine contract: Engine publishes EngineShutdownEvent
// FIRST (engine.cpp:530), subsystems hold RAII Subscriptions and publish via `this`.
#include "core/event.hpp"
#include <cstdio>
#include <memory>
#include <string>

using namespace burhan;

// A subsystem: holds a Subscription and captures `this` in its handler.
struct Subsystem {
    std::string name;
    EventBus* bus;
    bool alive = true;
    Subscription sub;
    std::unique_ptr<int> token_ = std::make_unique<int>(7);

    Subsystem(EventBus* b, std::string n) : name(std::move(n)), bus(b) {
        sub = bus->subscribe(kEngineShutdownEventId, [this](const Event&) {
            // Reads instance state through `this`.
            int v = *token_;
            std::printf("    handler ran for %s (alive=%d v=%d)\n", name.c_str(), (int)alive, v);
            if (!alive) std::printf("    *** USE AFTER FREE: %s handler ran after destructor ***\n", name.c_str());
            return Status::success();
        });
    }
    ~Subsystem() {
        std::printf("    ~Subsystem %s\n", name.c_str());
        alive = false;
        token_.reset();   // frees the pointee the handler still reads
        // sub's dtor runs here, while the bus may be mid-dispatch
    }
};

int main() {
    EventBus bus;
    bus.registerBuiltinEvents();

    // Two subsystems on the engine thread, as documented. Priority puts the
    // destroyer first; it destroys the *other* one during dispatch.
    std::unique_ptr<Subsystem> victim;
    auto destroyer = std::make_unique<Subsystem>(&bus, "destroyer-A");
    victim = std::make_unique<Subsystem>(&bus, "victim-B");

    // Re-register destroyer with a handler that destroys victim mid-dispatch.
    destroyer->sub = bus.subscribe(
        kEngineShutdownEventId,
        [&victim](const Event&) {
            std::printf("    destroyer-A resets victim-B during dispatch\n");
            victim.reset();
            return Status::success();
        },
        SubscriptionOptions{.priority = 10});

    std::printf("publishing EngineShutdownEvent with 2 subscribers\n");
    EngineShutdownEvent ev;
    bus.publish(ev);
    std::printf("survived publish\n");
    return 0;
}
