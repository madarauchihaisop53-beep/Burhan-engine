// Engine event/message architecture.
//
// Why this exists: subsystems (renderer, assets, scene, physics, scripting,
// editor, AI) need to communicate without depending on each other. The
// EventBus is the single, typed, observable channel for that: subsystems
// *publish* events and *subscribe* to them, and never hold pointers to each
// other. This header is the whole public contract; see
// docs/CORE_ARCHITECTURE.md §2-§5 for the full design.
//
// Concepts:
//   * Event — an immutable notification (EngineInitialized, SceneLoaded,
//     AssetImported, ...). Events are fire-and-forget: the publisher does
//     not wait for a reply. For that reason events are NOT commands (which
//     mutate state and are undoable — see scene/commands.hpp) and NOT
//     requests (which expect a Result — call the function directly).
//     EventKind documents the intent; the bus treats all kinds the same.
//   * EventDescriptor — the registered identity of an event type: numeric
//     id, name, category, kind. Registration is explicit and validated;
//     publishing an unregistered type is an error, never a silent drop.
//   * Subscription — an RAII token. Destroying it unsubscribes. This is
//     the lifetime story: a subscriber that goes away stops receiving
//     events without a separate "please unsubscribe" call, and a
//     subscriber destroyed *during* dispatch cannot be called again
//     (dispatch works on a snapshot taken under lock).
//
// Guarantees:
//   * Thread-safe: register/subscribe/publish/enqueue may be called from
//     any thread. Handlers run on the publisher's thread (sync) or the
//     dispatcher's thread (queued), outside the bus lock, so handlers may
//     subscribe/unsubscribe/publish re-entrantly without deadlock.
//   * Ordering: subscribers run in priority order (higher first), then
//     subscription order. Queued events dispatch FIFO.
//   * Failure isolation: a throwing or failing handler is reported via
//     ErrorReporter and never stops the remaining subscribers.
//   * No global state: the bus is instance-owned (Engine owns one). Tests
//     create their own. There is no singleton to leak between tests.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/error.hpp"
#include "core/result.hpp"

namespace burhan {

namespace reflect {
class TypeRegistry;  // forward: reflection is a separate, independent system
}

using EventId = uint64_t;
constexpr EventId kInvalidEventId = 0;

// Intent of an event type. The bus dispatches all kinds identically; the
// kind exists so reviewers and diagnostics can tell notifications apart
// from commands/requests at a glance.
enum class EventKind : int32_t {
    Notification = 0,  // fire-and-forget fact ("scene loaded")
    Command = 1,       // asks for a state change (prefer undoable commands for world edits)
    Request = 2,       // asks for data (prefer a direct Result-returning call)
};

const char* eventKindName(EventKind kind);

struct EventDescriptor {
    EventId id = kInvalidEventId;
    std::string name;
    std::string category;
    EventKind kind = EventKind::Notification;
};

// Base class for all events. Derived events carry the payload as plain
// fields; the bus only needs the id/name. Sequence and timestamp are
// assigned by the bus at dispatch time (mutable so publish takes a
// const reference).
class Event {
public:
    virtual ~Event() = default;
    virtual EventId eventId() const = 0;
    virtual std::string eventName() const = 0;

    uint64_t sequence() const { return sequence_; }
    double timestamp() const { return timestamp_; }
    void setDispatchInfo(uint64_t sequence, double timestamp) const {
        sequence_ = sequence;
        timestamp_ = timestamp;
    }

private:
    mutable uint64_t sequence_ = 0;
    mutable double timestamp_ = 0.0;
};

// Handler returns Status so failures are first-class: a handler that
// returns !ok is reported via ErrorReporter and dispatch continues.
// Handlers must not throw; the bus catches anyway and reports.
using EventHandler = std::function<Status(const Event&)>;
using EventFilter = std::function<bool(const Event&)>;

struct SubscriptionOptions {
    int priority = 0;          // higher runs first; ties break by subscription order
    bool once = false;         // auto-unsubscribe after the first invocation
    EventFilter filter = nullptr;  // nullptr = accept all; false = skip this event
};

// RAII subscription token. Move-only; destroying unsubscribes.
// The bus must outlive the token (Engine owns both, declared so the bus
// is destroyed last — see runtime/engine.hpp).
class Subscription {
public:
    Subscription() = default;
    Subscription(class EventBus* bus, uint64_t token) : bus_(bus), token_(token) {}
    ~Subscription();

    Subscription(const Subscription&) = delete;
    Subscription& operator=(const Subscription&) = delete;
    Subscription(Subscription&& other) noexcept : bus_(other.bus_), token_(other.token_) {
        other.bus_ = nullptr;
        other.token_ = 0;
    }
    Subscription& operator=(Subscription&& other) noexcept {
        if (this != &other) {
            unsubscribe();
            bus_ = other.bus_;
            token_ = other.token_;
            other.bus_ = nullptr;
            other.token_ = 0;
        }
        return *this;
    }

    void unsubscribe();
    bool valid() const { return bus_ != nullptr && token_ != 0; }
    uint64_t token() const { return token_; }

private:
    class EventBus* bus_ = nullptr;
    uint64_t token_ = 0;
};

class EventBus {
public:
    EventBus();
    ~EventBus();

    EventBus(const EventBus&) = delete;
    EventBus& operator=(const EventBus&) = delete;

    // Non-owning: the reporter must outlive the bus. Dispatch failures are
    // reported here; without a reporter they go to the engine log.
    void setErrorReporter(ErrorReporter* reporter);
    // Optional, non-owning integration with reflection: when a registry is
    // bound, publish() warns (once per event id, via the ErrorReporter)
    // when the event type was never declared to it with reflectEventType().
    // The publish still succeeds — this is a discoverability diagnostic for
    // tools/AI that enumerate events, not a correctness gate.
    void setTypeRegistry(reflect::TypeRegistry* registry);

    // --- registration -----------------------------------------------------
    // Explicit, validated registration. Duplicate names/ids are rejected
    // with AlreadyExists and reported; empty names are InvalidArgument.
    //
    // Three forms, all validated the same way:
    //   registerEventType<MyEvent>(category)  the event type declares its
    //       own stable id and name (eventId()/eventName()). This is the
    //       form modules should use: the id lives next to the payload and
    //       publisher and subscriber cannot disagree about it.
    //   registerEventType(id, name, ...)  explicit id, for event
    //       identities that live outside C++ (scripting, C bindings).
    //   registerEventType(name, category)  auto-assigned id, for
    //       dynamically declared events; publish/enqueue by that id.
    Result<EventId> registerEventType(EventId id, const std::string& name,
                                      const std::string& category = "",
                                      EventKind kind = EventKind::Notification);
    Result<EventId> registerEventType(const std::string& name, const std::string& category = "",
                                      EventKind kind = EventKind::Notification);
    Result<EventId> registerEventType(const EventDescriptor& descriptor);

    // Typed registration: reads the identity the event type declares.
    // The event must be default-constructible (true for every engine event;
    // payload fields have defaults).
    template <class TEvent>
    Result<EventId> registerEventType(const std::string& category = "", const std::string& name = "") {
        static_assert(std::is_base_of<Event, TEvent>::value, "TEvent must derive from burhan::Event");
        static_assert(std::is_default_constructible<TEvent>::value,
                      "typed event registration needs a default-constructible event");
        const TEvent probe;
        EventDescriptor descriptor;
        descriptor.id = probe.eventId();
        descriptor.name = name.empty() ? probe.eventName() : name;
        descriptor.category = category;
        return registerEventType(descriptor);
    }
    // Registers the built-in engine events (idempotent: re-registering is
    // a no-op success). Call once at engine start.
    void registerBuiltinEvents();

    // Lookups return pointers owned by the bus. Stable for the bus's
    // lifetime: the bus never removes a registered event type.
    const EventDescriptor* findEventType(EventId id) const;
    const EventDescriptor* findEventTypeByName(const std::string& name) const;
    std::vector<EventDescriptor> eventTypes() const;

    // --- subscription -----------------------------------------------------
    Subscription subscribe(EventId id, EventHandler handler, SubscriptionOptions options = {});
    // Convenience: subscribe by registered name. Returns an invalid token
    // (and reports) when the name is unknown.
    Subscription subscribeByName(const std::string& name, EventHandler handler,
                                 SubscriptionOptions options = {});
    bool unsubscribe(uint64_t token);
    size_t subscriberCount(EventId id) const;
    size_t totalSubscribers() const;

    // --- dispatch ---------------------------------------------------------
    // Synchronous: invokes subscribers on the caller's thread before
    // returning. Returns failure only when the bus is shut down or the
    // event type is not registered; individual handler failures are
    // reported (see stats().failed) and do not fail the publish.
    Status publish(const Event& event);
    // Queued: copies the event into the FIFO queue for dispatchQueued().
    // The caller keeps ownership of `event` until dispatch; the queue
    // holds a shared_ptr so the payload outlives the caller.
    Status enqueue(std::shared_ptr<const Event> event);
    // Drains the queue FIFO, dispatching each event synchronously.
    // Returns the number of events dispatched.
    size_t dispatchQueued();
    size_t queuedCount() const;
    void clearQueue();

    // --- diagnostics / shutdown -------------------------------------------
    struct Stats {
        uint64_t published = 0;    // publish() calls accepted
        uint64_t dispatched = 0;   // events fully dispatched (sync + queued)
        uint64_t failed = 0;       // handler invocations that failed/threw
        uint64_t dropped = 0;      // publishes rejected (shutdown/unregistered)
        uint64_t enqueued = 0;     // events accepted into the queue
        size_t subscribers = 0;
        size_t eventTypes = 0;
        size_t queued = 0;
    };
    Stats stats() const;
    std::string diagnostics() const;

    // Clears subscribers and the queue; further publish/enqueue fail.
    // Safe to call more than once.
    //
    // Subscription lifetime across shutdown: all subscriptions are dropped.
    // A Subscription token that outlives shutdown() becomes inert — calling
    // unsubscribe() on it is a harmless no-op, and it will NOT receive events
    // even after reopen(). This is deliberate: the owners of those handlers are
    // being destroyed by the same shutdown, so keeping the entries would leave
    // the bus holding captures into freed memory. Re-subscribe after reopen().
    //
    // Registered event *types* are kept, so no re-registration is needed.
    void shutdown();
    bool isShutdown() const;
    // Makes a shut-down bus usable again: clears the shutdown flag and drops
    // any stale subscribers/queued events. Registered event types survive.
    // Call before re-initialising modules. A no-op on a live bus.
    // (Engine::shutdown() shuts the bus down and Engine::initialize() reopens
    // it, because the Engine itself is re-initialisable and owns one bus.)
    void reopen();

private:
    struct Subscriber {
        uint64_t token = 0;
        EventId eventId = kInvalidEventId;
        EventHandler handler;
        EventFilter filter;
        int priority = 0;
        bool once = false;
        uint64_t order = 0;
    };

    void reportError(const Error& error);
    Status dispatchNow(const Event& event);
    // Reflection binding diagnostic; runs outside the bus lock because it
    // calls into the registry (lock order is always bus -> registry).
    void warnIfUnreflected(const Event& event);

    // Recursive: error reporting happens while the lock is held, and a
    // handler may re-enter the bus (subscribe/publish) on the same thread.
    mutable std::recursive_mutex mutex_;
    // unique_ptr so descriptors have stable addresses: findEventType() may
    // hand out a pointer that stays valid for the bus's lifetime even while
    // another thread registers further event types.
    std::unordered_map<EventId, std::unique_ptr<EventDescriptor>> types_;
    std::unordered_map<std::string, EventId> nameToId_;
    std::unordered_map<EventId, std::vector<Subscriber>> subscribers_;
    std::queue<std::shared_ptr<const Event>> queue_;
    uint64_t nextEventId_ = 1;
    uint64_t nextToken_ = 1;
    uint64_t nextOrder_ = 1;
    uint64_t sequence_ = 0;
    bool shutdown_ = false;
    ErrorReporter* reporter_ = nullptr;
    reflect::TypeRegistry* registry_ = nullptr;
    uint64_t publishedCount_ = 0;
    uint64_t dispatchedCount_ = 0;
    uint64_t failedCount_ = 0;
    uint64_t droppedCount_ = 0;
    uint64_t enqueuedCount_ = 0;
    std::unordered_set<EventId> unreflectedWarned_;
};

// ---------------------------------------------------------------------------
// Reflection bridge
//
// Declares a registered event type in the TypeRegistry so editor/AI tooling
// can enumerate events, their payload field names and their category without
// a per-event hand-written registration. Only EventDescriptor-level metadata
// is published (id/name/category/kind) — the reflective model understands
// scalars, vectors, colors and strings, not per-event payload classes, so
// payload fields stay C++-side (see docs/CORE_ARCHITECTURE.md §14).
// ---------------------------------------------------------------------------

Result<void> reflectEventType(reflect::TypeRegistry& registry, const EventDescriptor& descriptor,
                              const std::string& module = "events");

// ---------------------------------------------------------------------------
// Built-in engine events
//
// Fixed ids (1000+) so subscribers can bind before registration and so the
// ids are stable in logs. Modules register their own types with
// registerEventType(); these are only the engine-lifecycle facts.
// ---------------------------------------------------------------------------

constexpr EventId kEngineInitializedEventId = 1001;
constexpr EventId kEngineShutdownEventId = 1002;
constexpr EventId kModuleRegisteredEventId = 1003;
constexpr EventId kModuleInitializedEventId = 1004;
constexpr EventId kModuleInitializationFailedEventId = 1005;
constexpr EventId kSceneLoadedEventId = 1006;
constexpr EventId kSceneUnloadedEventId = 1007;
constexpr EventId kAssetImportedEventId = 1008;
constexpr EventId kAssetLoadingFailedEventId = 1009;
constexpr EventId kConfigurationChangedEventId = 1010;
constexpr EventId kResourceDestroyedEventId = 1011;
constexpr EventId kApplicationPausedEventId = 1012;
constexpr EventId kApplicationResumedEventId = 1013;

struct EngineInitializedEvent : Event {
    EventId eventId() const override { return kEngineInitializedEventId; }
    std::string eventName() const override { return "EngineInitialized"; }
    std::string engineVersion;
};

struct EngineShutdownEvent : Event {
    EventId eventId() const override { return kEngineShutdownEventId; }
    std::string eventName() const override { return "EngineShutdown"; }
};

struct ModuleRegisteredEvent : Event {
    EventId eventId() const override { return kModuleRegisteredEventId; }
    std::string eventName() const override { return "ModuleRegistered"; }
    std::string moduleName;
};

struct ModuleInitializedEvent : Event {
    EventId eventId() const override { return kModuleInitializedEventId; }
    std::string eventName() const override { return "ModuleInitialized"; }
    std::string moduleName;
};

struct ModuleInitializationFailedEvent : Event {
    EventId eventId() const override { return kModuleInitializationFailedEventId; }
    std::string eventName() const override { return "ModuleInitializationFailed"; }
    std::string moduleName;
    std::string errorMessage;
};

struct SceneLoadedEvent : Event {
    EventId eventId() const override { return kSceneLoadedEventId; }
    std::string eventName() const override { return "SceneLoaded"; }
    std::string sceneName;
    size_t entityCount = 0;
};

struct SceneUnloadedEvent : Event {
    EventId eventId() const override { return kSceneUnloadedEventId; }
    std::string eventName() const override { return "SceneUnloaded"; }
    std::string sceneName;
};

struct AssetImportedEvent : Event {
    EventId eventId() const override { return kAssetImportedEventId; }
    std::string eventName() const override { return "AssetImported"; }
    std::string assetPath;
    uint64_t assetId = 0;
};

struct AssetLoadingFailedEvent : Event {
    EventId eventId() const override { return kAssetLoadingFailedEventId; }
    std::string eventName() const override { return "AssetLoadingFailed"; }
    std::string assetPath;
    std::string errorMessage;
};

struct ConfigurationChangedEvent : Event {
    EventId eventId() const override { return kConfigurationChangedEventId; }
    std::string eventName() const override { return "ConfigurationChanged"; }
    std::string key;
    std::string value;
};

struct ResourceDestroyedEvent : Event {
    EventId eventId() const override { return kResourceDestroyedEventId; }
    std::string eventName() const override { return "ResourceDestroyed"; }
    std::string resourceKind;
    uint64_t resourceId = 0;
};

struct ApplicationPausedEvent : Event {
    EventId eventId() const override { return kApplicationPausedEventId; }
    std::string eventName() const override { return "ApplicationPaused"; }
};

struct ApplicationResumedEvent : Event {
    EventId eventId() const override { return kApplicationResumedEventId; }
    std::string eventName() const override { return "ApplicationResumed"; }
};

}  // namespace burhan
