// Event/message architecture tests: registration, dispatch, queueing,
// lifetime, ordering, failure isolation, concurrency, shutdown, and
// integration with errors/reflection/Engine. See docs/CORE_ARCHITECTURE.md.

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/event.hpp"
#include "core/reflect.hpp"
#include "runtime/engine.hpp"
#include "test_framework.hpp"

using namespace burhan;

namespace {

constexpr EventId kTestEventId = 5001;
constexpr EventId kOtherEventId = 5002;

struct TestEvent : Event {
    EventId eventId() const override { return kTestEventId; }
    std::string eventName() const override { return "TestEvent"; }
    int payload = 0;
};

struct OtherEvent : Event {
    EventId eventId() const override { return kOtherEventId; }
    std::string eventName() const override { return "OtherEvent"; }
};

}  // namespace

TEST(event_registration_and_lookup) {
    EventBus bus;
    Result<EventId> id = bus.registerEventType<TestEvent>("test");
    EXPECT_TRUE(id.ok());
    EXPECT_TRUE(id.value() != kInvalidEventId);
    const EventDescriptor* byId = bus.findEventType(id.value());
    EXPECT_TRUE(byId != nullptr);
    EXPECT_STREQ("TestEvent", byId->name);
    const EventDescriptor* byName = bus.findEventTypeByName("TestEvent");
    EXPECT_TRUE(byName != nullptr);
    EXPECT_EQ(id.value(), byName->id);
    EXPECT_TRUE(bus.findEventTypeByName("NoSuchEvent") == nullptr);
    EXPECT_TRUE(bus.findEventType(kInvalidEventId) == nullptr);
    EXPECT_EQ(static_cast<size_t>(1), bus.eventTypes().size());
}

TEST(event_duplicate_registration_is_rejected) {
    EventBus bus;
    CollectingErrorHandler collector;
    ErrorReporter reporter;
    reporter.setHandler(&collector);
    bus.setErrorReporter(&reporter);

    EXPECT_TRUE(bus.registerEventType("DupEvent").ok());
    Result<EventId> duplicate = bus.registerEventType("DupEvent");
    EXPECT_FALSE(duplicate.ok());
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::AlreadyExists), static_cast<int32_t>(duplicate.error().code));
    EXPECT_EQ(static_cast<size_t>(1), collector.count());

    Result<EventId> empty = bus.registerEventType("");
    EXPECT_FALSE(empty.ok());
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::InvalidArgument), static_cast<int32_t>(empty.error().code));
}

TEST(event_publishing_reaches_subscribers_with_payload) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    int received = -1;
    Subscription sub = bus.subscribeByName("TestEvent", [&](const Event& event) {
        received = static_cast<const TestEvent&>(event).payload;
        return Status::success();
    });
    EXPECT_TRUE(sub.valid());
    TestEvent event;
    event.payload = 42;
    Status status = bus.publish(event);
    EXPECT_TRUE(status.ok);
    EXPECT_EQ(42, received);
    EXPECT_EQ(static_cast<size_t>(1), bus.subscriberCount(bus.findEventTypeByName("TestEvent")->id));
    EXPECT_EQ(static_cast<uint64_t>(1), bus.stats().dispatched);
}

TEST(event_multiple_subscribers_all_run) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    std::vector<int> calls;
    Subscription a = bus.subscribeByName("TestEvent", [&](const Event&) {
        calls.push_back(1);
        return Status::success();
    });
    Subscription b = bus.subscribeByName("TestEvent", [&](const Event&) {
        calls.push_back(2);
        return Status::success();
    });
    Subscription c = bus.subscribeByName("TestEvent", [&](const Event&) {
        calls.push_back(3);
        return Status::success();
    });
    TestEvent event;
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(static_cast<size_t>(3), calls.size());
    EXPECT_EQ(1, calls[0]);
    EXPECT_EQ(2, calls[1]);
    EXPECT_EQ(3, calls[2]);
    EXPECT_EQ(static_cast<size_t>(3), bus.totalSubscribers());
}

TEST(event_unsubscription_stops_delivery) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    int count = 0;
    Subscription sub = bus.subscribeByName("TestEvent", [&](const Event&) {
        ++count;
        return Status::success();
    });
    TestEvent event;
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(1, count);
    sub.unsubscribe();
    EXPECT_FALSE(sub.valid());
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(1, count);
    EXPECT_EQ(static_cast<size_t>(0), bus.totalSubscribers());
    // RAII: destroying the token unsubscribes.
    {
        Subscription scoped = bus.subscribeByName("TestEvent", [&](const Event&) {
            ++count;
            return Status::success();
        });
        EXPECT_TRUE(bus.publish(event).ok);
        EXPECT_EQ(2, count);
    }
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(2, count);
}

TEST(event_subscriber_lifetime_is_safe) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    int count = 0;
    // A subscriber destroyed mid-dispatch must not be called again, and
    // must not crash the in-flight dispatch.
    Subscription* late = nullptr;
    Subscription early = bus.subscribeByName("TestEvent", [&](const Event&) {
        ++count;
        if (late != nullptr) {
            late->unsubscribe();
        }
        return Status::success();
    });
    Subscription lateSub = bus.subscribeByName("TestEvent", [&](const Event&) {
        ++count;
        return Status::success();
    });
    late = &lateSub;
    TestEvent event;
    EXPECT_TRUE(bus.publish(event).ok);
    // Only the first subscriber runs: it unsubscribed the second one before the
    // bus reached it, and a subscriber that is gone by the time its turn comes
    // must not be called (S5-001). This assertion used to expect 2, which
    // encoded the use-after-free: the entry was skipped only after its owner
    // had already been freed.
    EXPECT_EQ(1, count);
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(2, count);
    EXPECT_EQ(static_cast<size_t>(1), bus.totalSubscribers());
}

TEST(event_ordering_respects_priority_then_subscription_order) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    std::vector<std::string> order;
    Subscription low = bus.subscribeByName("TestEvent",
                                           [&](const Event&) { order.push_back("low"); return Status::success(); },
                                           SubscriptionOptions{0, false, nullptr});
    Subscription high = bus.subscribeByName("TestEvent",
                                            [&](const Event&) { order.push_back("high"); return Status::success(); },
                                            SubscriptionOptions{10, false, nullptr});
    Subscription mid = bus.subscribeByName("TestEvent",
                                           [&](const Event&) { order.push_back("mid"); return Status::success(); },
                                           SubscriptionOptions{5, false, nullptr});
    TestEvent event;
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(static_cast<size_t>(3), order.size());
    EXPECT_STREQ("high", order[0]);
    EXPECT_STREQ("mid", order[1]);
    EXPECT_STREQ("low", order[2]);
}

TEST(event_queued_dispatch_is_fifo_and_deferred) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    std::vector<int> received;
    Subscription sub = bus.subscribeByName("TestEvent", [&](const Event& event) {
        received.push_back(static_cast<const TestEvent&>(event).payload);
        return Status::success();
    });
    auto first = std::make_shared<TestEvent>();
    first->payload = 1;
    auto second = std::make_shared<TestEvent>();
    second->payload = 2;
    EXPECT_TRUE(bus.enqueue(first).ok);
    EXPECT_TRUE(bus.enqueue(second).ok);
    EXPECT_EQ(static_cast<size_t>(2), bus.queuedCount());
    EXPECT_TRUE(received.empty());  // nothing dispatched yet
    EXPECT_EQ(static_cast<size_t>(2), bus.dispatchQueued());
    EXPECT_EQ(static_cast<size_t>(2), received.size());
    EXPECT_EQ(1, received[0]);
    EXPECT_EQ(2, received[1]);
    EXPECT_EQ(static_cast<size_t>(0), bus.queuedCount());
    EXPECT_EQ(static_cast<size_t>(0), bus.dispatchQueued());
}

TEST(event_synchronous_dispatch_runs_before_publish_returns) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    bool ran = false;
    Subscription sub = bus.subscribeByName("TestEvent", [&](const Event&) {
        ran = true;
        return Status::success();
    });
    TestEvent event;
    EXPECT_FALSE(ran);
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_TRUE(ran);
}

TEST(event_invalid_publish_is_reported_not_silent) {
    EventBus bus;
    CollectingErrorHandler collector;
    ErrorReporter reporter;
    reporter.setHandler(&collector);
    bus.setErrorReporter(&reporter);
    TestEvent event;  // never registered
    Status status = bus.publish(event);
    EXPECT_FALSE(status.ok);
    EXPECT_EQ(static_cast<size_t>(1), collector.count());
    EXPECT_EQ(static_cast<uint64_t>(1), bus.stats().dropped);
    EXPECT_EQ(static_cast<uint64_t>(0), bus.stats().dispatched);
}

TEST(event_subscriber_failure_is_isolated_and_reported) {
    EventBus bus;
    CollectingErrorHandler collector;
    ErrorReporter reporter;
    reporter.setHandler(&collector);
    bus.setErrorReporter(&reporter);
    bus.registerEventType<TestEvent>("test");
    bool secondRan = false;
    Subscription failing = bus.subscribeByName("TestEvent", [](const Event&) {
        return Status::failure("handler exploded");
    });
    Subscription healthy = bus.subscribeByName("TestEvent", [&](const Event&) {
        secondRan = true;
        return Status::success();
    });
    TestEvent event;
    // Publish still succeeds: handler failures are reported, not fatal.
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_TRUE(secondRan);
    EXPECT_EQ(static_cast<uint64_t>(1), bus.stats().failed);
    EXPECT_EQ(static_cast<size_t>(1), collector.count());
    EXPECT_STREQ("handler exploded", collector.errors()[0].message);
    EXPECT_EQ(static_cast<int32_t>(ErrorCategory::Event), static_cast<int32_t>(collector.errors()[0].category));
}

TEST(event_throwing_handler_is_caught_and_reported) {
    EventBus bus;
    CollectingErrorHandler collector;
    ErrorReporter reporter;
    reporter.setHandler(&collector);
    bus.setErrorReporter(&reporter);
    bus.registerEventType<TestEvent>("test");
    Subscription throwing = bus.subscribeByName("TestEvent", [](const Event&) -> Status {
        throw std::runtime_error("boom");
    });
    TestEvent event;
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(static_cast<uint64_t>(1), bus.stats().failed);
    EXPECT_EQ(static_cast<size_t>(1), collector.count());
}

TEST(event_filtering_skips_non_matching_events) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    int count = 0;
    SubscriptionOptions options;
    options.filter = [](const Event& event) {
        return static_cast<const TestEvent&>(event).payload > 10;
    };
    Subscription sub = bus.subscribeByName("TestEvent",
                                           [&](const Event&) {
                                               ++count;
                                               return Status::success();
                                           },
                                           options);
    TestEvent small;
    small.payload = 5;
    TestEvent large;
    large.payload = 50;
    EXPECT_TRUE(bus.publish(small).ok);
    EXPECT_EQ(0, count);
    EXPECT_TRUE(bus.publish(large).ok);
    EXPECT_EQ(1, count);
}

TEST(event_once_subscription_fires_exactly_once) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    int count = 0;
    SubscriptionOptions options;
    options.once = true;
    Subscription sub = bus.subscribeByName("TestEvent",
                                           [&](const Event&) {
                                               ++count;
                                               return Status::success();
                                           },
                                           options);
    TestEvent event;
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(1, count);
    EXPECT_EQ(static_cast<size_t>(0), bus.totalSubscribers());
}

TEST(event_concurrent_publishing_is_thread_safe) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    std::atomic<int> received{0};
    Subscription sub = bus.subscribeByName("TestEvent", [&](const Event&) {
        received.fetch_add(1, std::memory_order_relaxed);
        return Status::success();
    });
    constexpr int kThreads = 4;
    constexpr int kPerThread = 50;
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&bus]() {
            for (int i = 0; i < kPerThread; ++i) {
                TestEvent event;
                bus.publish(event);
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    EXPECT_EQ(kThreads * kPerThread, received.load());
    EXPECT_EQ(static_cast<uint64_t>(kThreads * kPerThread), bus.stats().dispatched);
}

TEST(event_shutdown_rejects_publish_and_clears_state) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    Subscription sub = bus.subscribeByName("TestEvent", [](const Event&) { return Status::success(); });
    auto queued = std::make_shared<TestEvent>();
    EXPECT_TRUE(bus.enqueue(queued).ok);
    bus.shutdown();
    EXPECT_TRUE(bus.isShutdown());
    EXPECT_EQ(static_cast<size_t>(0), bus.totalSubscribers());
    EXPECT_EQ(static_cast<size_t>(0), bus.queuedCount());
    TestEvent event;
    EXPECT_FALSE(bus.publish(event).ok);
    EXPECT_FALSE(bus.enqueue(std::make_shared<TestEvent>()).ok);
    EXPECT_EQ(static_cast<size_t>(0), bus.dispatchQueued());
    // Shutdown is idempotent.
    bus.shutdown();
    EXPECT_TRUE(bus.isShutdown());
}

TEST(event_builtin_events_register_idempotently) {
    EventBus bus;
    bus.registerBuiltinEvents();
    EXPECT_TRUE(bus.findEventTypeByName("EngineInitialized") != nullptr);
    EXPECT_TRUE(bus.findEventTypeByName("SceneLoaded") != nullptr);
    EXPECT_TRUE(bus.findEventTypeByName("AssetImported") != nullptr);
    EXPECT_TRUE(bus.findEventTypeByName("ApplicationPaused") != nullptr);
    const size_t count = bus.eventTypes().size();
    bus.registerBuiltinEvents();  // second call is a no-op
    EXPECT_EQ(count, bus.eventTypes().size());

    int seen = 0;
    Subscription sub = bus.subscribeByName("EngineInitialized", [&](const Event& event) {
        ++seen;
        EXPECT_STREQ("1.0", static_cast<const EngineInitializedEvent&>(event).engineVersion);
        return Status::success();
    });
    EngineInitializedEvent initialized;
    initialized.engineVersion = "1.0";
    EXPECT_TRUE(bus.publish(initialized).ok);
    EXPECT_EQ(1, seen);
}

TEST(event_diagnostics_report_counts) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    Subscription sub = bus.subscribeByName("TestEvent", [](const Event&) { return Status::success(); });
    TestEvent event;
    EXPECT_TRUE(bus.publish(event).ok);
    const std::string text = bus.diagnostics();
    EXPECT_TRUE(text.find("EventBus") != std::string::npos);
    EXPECT_TRUE(text.find("dispatched=1") != std::string::npos);
    const EventBus::Stats stats = bus.stats();
    EXPECT_EQ(static_cast<uint64_t>(1), stats.published);
    EXPECT_EQ(static_cast<uint64_t>(1), stats.dispatched);
    EXPECT_EQ(static_cast<size_t>(1), stats.eventTypes);
    EXPECT_EQ(static_cast<size_t>(1), stats.subscribers);
}

// --- Integration: events + reflection + errors + Engine --------------------

TEST(event_dispatch_with_reflected_event_types) {
    // Event types registered as reflected types validate through the
    // registry when the bus is bound to one.
    reflect::TypeRegistry registry;
    reflect::TypeInfo info;
    info.name = "TestEvent";
    info.category = "test";
    info.kind = reflect::TypeKind::Event;
    EXPECT_TRUE(registry.registerType(std::move(info)).ok());

    EventBus bus;
    bus.setTypeRegistry(&registry);
    bus.registerEventType<TestEvent>("test");
    int count = 0;
    Subscription sub = bus.subscribeByName("TestEvent", [&](const Event&) {
        ++count;
        return Status::success();
    });
    TestEvent event;
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(1, count);
    EXPECT_TRUE(registry.findType("TestEvent") != nullptr);
}

TEST(event_reflected_types_expose_event_metadata) {
    EventBus bus;
    reflect::TypeRegistry registry;
    bus.setTypeRegistry(&registry);
    EXPECT_TRUE(bus.registerEventType<TestEvent>("test").ok());
    const EventDescriptor* descriptor = bus.findEventTypeByName("TestEvent");
    EXPECT_TRUE(descriptor != nullptr);
    EXPECT_TRUE(reflectEventType(registry, *descriptor).ok());
    const auto info = registry.findType("TestEvent");
    EXPECT_TRUE(info != nullptr);
    EXPECT_STREQ("test", info->category);
    EXPECT_STREQ("events", info->moduleName);
    EXPECT_TRUE(info->kind == reflect::TypeKind::Event);
    EXPECT_STREQ("5001", std::string(info->findAttribute("eventId").value_or("")));
    EXPECT_STREQ("Notification", std::string(info->findAttribute("kind").value_or("")));
    // Reflecting the same event twice is a registration conflict, reported
    // through the centralized reporter rather than swallowed.
    EXPECT_FALSE(reflectEventType(registry, *descriptor).ok());
    EXPECT_FALSE(reflectEventType(registry, EventDescriptor{}).ok());
}

TEST(event_unreflected_type_warns_once_and_still_dispatches) {
    reflect::TypeRegistry registry;
    CollectingErrorHandler collector;
    ErrorReporter reporter;
    reporter.setHandler(&collector);
    registry.setErrorReporter(&reporter);

    EventBus bus;
    bus.setErrorReporter(&reporter);
    bus.setTypeRegistry(&registry);
    EXPECT_TRUE(bus.registerEventType<TestEvent>("test").ok());
    int count = 0;
    Subscription sub = bus.subscribeByName("TestEvent", [&](const Event&) {
        ++count;
        return Status::success();
    });
    TestEvent event;
    // The advisory reflection check never blocks delivery.
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(2, count);
    EXPECT_EQ(static_cast<size_t>(1), collector.count());
    EXPECT_EQ(static_cast<int32_t>(Severity::Warning), static_cast<int32_t>(collector.errors()[0].severity));
    EXPECT_EQ(static_cast<int32_t>(ErrorCategory::Event),
              static_cast<int32_t>(collector.errors()[0].category));
}

TEST(engine_reflects_builtin_event_types) {
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_event_reflect_test")};
    projectFs.createDirectories(".");
    Engine engine;
    EngineConfig config;
    config.projectFiles = &projectFs;
    EXPECT_TRUE(engine.initialize(config).ok);
    std::vector<EventDescriptor> descriptors = engine.eventBus().eventTypes();
    EXPECT_EQ(static_cast<size_t>(13), descriptors.size());
    EXPECT_TRUE(engine.typeRegistry().typeCount() >= descriptors.size());
    const auto sceneLoaded = engine.typeRegistry().findType("SceneLoaded");
    EXPECT_TRUE(sceneLoaded != nullptr);
    EXPECT_STREQ("scene", sceneLoaded->category);
    EXPECT_STREQ("events", sceneLoaded->moduleName);
    EXPECT_TRUE(sceneLoaded->kind == reflect::TypeKind::Event);
    EXPECT_STREQ("1006", std::string(sceneLoaded->findAttribute("eventId").value_or("")));
    engine.shutdown();
}

TEST(engine_publishes_lifecycle_events) {
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_event_engine_test")};
    projectFs.createDirectories(".");
    Engine engine;
    EngineConfig config;
    config.projectFiles = &projectFs;
    int initializedSeen = 0;
    int shutdownSeen = 0;
    // Subscribe before initialize: the bus must already have built-ins.
    Subscription subInit = engine.eventBus().subscribeByName("EngineInitialized", [&](const Event&) {
        ++initializedSeen;
        return Status::success();
    });
    Subscription subDown = engine.eventBus().subscribeByName("EngineShutdown", [&](const Event&) {
        ++shutdownSeen;
        return Status::success();
    });
    EXPECT_TRUE(engine.initialize(config).ok);
    EXPECT_EQ(1, initializedSeen);
    EXPECT_TRUE(engine.typeRegistry().findType("EngineInitialized") != nullptr);
    EXPECT_TRUE(engine.typeRegistry().findType("SceneLoaded") != nullptr);
    const std::string diagnostics = engine.eventBus().diagnostics();
    EXPECT_TRUE(diagnostics.find("EventBus") != std::string::npos);
    engine.shutdown();
    EXPECT_EQ(1, shutdownSeen);
}

// S5-001 regression: handlers capture `this` on real subsystems, so a subscriber
// destroyed by an earlier handler in the same dispatch must never be invoked.
// Before the fix this was a heap-use-after-free under ASan and a SIGSEGV in a
// release build (docs/audit/AUDIT_2026-12-05.md, S5-001).
TEST(event_subscriber_destroyed_mid_dispatch_is_never_invoked) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");

    // A subsystem that owns state its handler reads through `this`, exactly the
    // shape used by rendering/scripting/editor subsystems.
    struct Subsystem {
        std::unique_ptr<int> live = std::make_unique<int>(7);
        bool destroyed = false;
        Subscription sub;
        explicit Subsystem(EventBus* bus) {
            sub = bus->subscribe(kTestEventId, [this](const Event&) {
                // Before the S5-001 fix this ran after ~Subsystem and read
                // freed memory (ASan heap-use-after-free, release SIGSEGV).
                EXPECT_FALSE(destroyed);
                return *live == 7 ? Status::success() : Status::failure("corrupt state");
            });
        }
        ~Subsystem() {
            destroyed = true;
            live.reset();
        }
    };

    // Token order decides dispatch order at equal priority (subscribe() assigns
    // `order` when a token is first registered and keeps it), so the destroyer
    // is registered FIRST. Default priority keeps the ordering assertion honest:
    // the test must not rely on priorities to arrange the sequence either.
    std::unique_ptr<Subsystem> victim;
    Subscription destroyer = bus.subscribe(kTestEventId, [&victim](const Event&) {
        if (victim) {
            victim.reset();
        }
        return Status::success();
    });
    victim = std::make_unique<Subsystem>(&bus);
    const uint64_t destroyedToken = victim->sub.token();

    TestEvent event;
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_TRUE(victim == nullptr);

    // The victim's subscription must be gone with it, so a later dispatch cannot
    // reach the freed object, and unsubscribe on the stale token is a no-op.
    EXPECT_EQ(static_cast<size_t>(1), bus.subscriberCount(kTestEventId));
    EXPECT_FALSE(bus.unsubscribe(destroyedToken));
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(static_cast<size_t>(1), bus.subscriberCount(kTestEventId));
}

// S5-007 regression: Engine::shutdown() closes the bus (so a late publish is
// refused instead of reaching subscribers whose owners were just destroyed),
// and Engine::initialize() reopens it because the Engine is re-initialisable.
//
// Subscriptions do NOT survive a shutdown/reopen cycle by design: their owners
// (the modules) are destroyed during shutdown, so the bus drops them rather than
// holding captures into freed memory. Lifecycle events therefore need a fresh
// subscription after re-initialisation, which this test pins down.
TEST(engine_shutdown_closes_the_bus_and_reinitialize_reopens_it) {
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_event_reopen_test")};
    projectFs.createDirectories(".");
    Engine engine;
    EngineConfig config;
    config.projectFiles = &projectFs;

    // Subscribers registered before initialize() receive the lifecycle events of
    // the FIRST run.
    int initializedSeen = 0;
    int shutdownSeen = 0;
    Subscription preInit = engine.eventBus().subscribeByName("EngineInitialized", [&](const Event&) {
        ++initializedSeen;
        return Status::success();
    });
    Subscription preDown = engine.eventBus().subscribeByName("EngineShutdown", [&](const Event&) {
        ++shutdownSeen;
        return Status::success();
    });

    EXPECT_TRUE(engine.initialize(config).ok);
    EXPECT_EQ(1, initializedSeen);
    EXPECT_FALSE(engine.eventBus().isShutdown());

    engine.shutdown();
    EXPECT_EQ(1, shutdownSeen);
    EXPECT_TRUE(engine.eventBus().isShutdown());  // closed by shutdown()

    // A publish after teardown is refused, not delivered to dead owners.
    TestEvent late;
    EXPECT_FALSE(engine.eventBus().publish(late).ok);

    // Re-initialise: the bus reopens, and event *types* survived, so a fresh
    // subscription works without re-registering anything.
    int reopenedSeen = 0;
    Subscription afterReopen;
    EXPECT_TRUE(engine.initialize(config).ok);
    EXPECT_FALSE(engine.eventBus().isShutdown());
    afterReopen = engine.eventBus().subscribeByName("EngineShutdown", [&](const Event&) {
        ++reopenedSeen;
        return Status::success();
    });

    // The pre-shutdown tokens are inert: they must not have been re-armed.
    EXPECT_EQ(1, initializedSeen);

    // Duplicate initialise is still refused after the reopen.
    EXPECT_FALSE(engine.initialize(config).ok);

    engine.shutdown();
    EXPECT_EQ(1, shutdownSeen);    // stale token stayed inert
    EXPECT_EQ(1, reopenedSeen);    // fresh subscription received the event
}

// S5-007 regression (bus level): reopen() restores a shut-down bus without
// losing registered event types, and drops stale subscriptions.
TEST(event_reopen_restores_the_bus_without_losing_event_types) {
    EventBus bus;
    bus.registerEventType<TestEvent>("test");
    int runs = 0;
    Subscription stale = bus.subscribeByName("TestEvent", [&](const Event&) {
        ++runs;
        return Status::success();
    });

    bus.shutdown();
    EXPECT_TRUE(bus.isShutdown());
    TestEvent event;
    EXPECT_FALSE(bus.publish(event).ok);
    EXPECT_EQ(0, runs);

    bus.reopen();
    EXPECT_FALSE(bus.isShutdown());
    // The old token is gone: publishing must not reach it, and the type is known.
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(0, runs);

    // A new subscription works immediately.
    Subscription fresh = bus.subscribeByName("TestEvent", [&](const Event&) {
        ++runs;
        return Status::success();
    });
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(1, runs);

    // Unsubscribing a stale token is a harmless no-op.
    stale.unsubscribe();
    EXPECT_TRUE(bus.publish(event).ok);
    EXPECT_EQ(2, runs);
}
