#include "core/event.hpp"

#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "core/log.hpp"
#include "core/reflect.hpp"
#include "core/time.hpp"

namespace burhan {
namespace {
constexpr const char* kTag = "events";
}

const char* eventKindName(EventKind kind) {
    switch (kind) {
        case EventKind::Notification: return "Notification";
        case EventKind::Command: return "Command";
        case EventKind::Request: return "Request";
    }
    return "Unknown";
}

EventBus::EventBus() = default;

EventBus::~EventBus() {
    // Subscriptions hold a raw bus pointer; the bus must be destroyed
    // before any Subscription token that references it. Engine declares
    // the bus before the tokens' owners for exactly this reason. As a
    // backstop, clear subscribers here so a late unsubscribe is a no-op.
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    subscribers_.clear();
    while (!queue_.empty()) {
        queue_.pop();
    }
}

void EventBus::setErrorReporter(ErrorReporter* reporter) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    reporter_ = reporter;
}

void EventBus::setTypeRegistry(reflect::TypeRegistry* registry) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    registry_ = registry;
}

void EventBus::reportError(const Error& error) {
    ErrorReporter* reporter = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        reporter = reporter_;
    }
    if (reporter != nullptr) {
        reporter->report(error);
    } else {
        Logger::instance().write(severityToLogLevel(error.severity),
                                 error.subsystem.empty() ? kTag : error.subsystem.c_str(),
                                 error.toString());
    }
}

Result<EventId> EventBus::registerEventType(EventId id, const std::string& name,
                                            const std::string& category, EventKind kind) {
    EventDescriptor descriptor;
    descriptor.id = id;
    descriptor.name = name;
    descriptor.category = category;
    descriptor.kind = kind;
    return registerEventType(descriptor);
}

Result<EventId> EventBus::registerEventType(const std::string& name, const std::string& category,
                                            EventKind kind) {
    EventDescriptor descriptor;
    descriptor.name = name;
    descriptor.category = category;
    descriptor.kind = kind;
    return registerEventType(descriptor);
}

Result<EventId> EventBus::registerEventType(const EventDescriptor& descriptor) {
    if (descriptor.name.empty()) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::InvalidArgument, ErrorCategory::Event,
                                        Severity::Error, "event type name must not be empty", "events");
        reportError(error);
        return Result<EventId>::failure(error);
    }
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (nameToId_.find(descriptor.name) != nameToId_.end()) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::AlreadyExists, ErrorCategory::Event, Severity::Error,
                                        "event type '" + descriptor.name + "' is already registered",
                                        "events");
        reportError(error);
        return Result<EventId>::failure(error);
    }
    EventDescriptor stored = descriptor;
    if (stored.id == kInvalidEventId) {
        stored.id = nextEventId_++;
    } else {
        if (types_.find(stored.id) != types_.end()) {
            Error error = BURHAN_MAKE_ERROR(ErrorCode::AlreadyExists, ErrorCategory::Event, Severity::Error,
                                            "event id " + std::to_string(stored.id) + " is already registered",
                                            "events");
            reportError(error);
            return Result<EventId>::failure(error);
        }
        // Keep the auto counter ahead of any fixed id (built-ins use 1000+).
        if (stored.id >= nextEventId_) {
            nextEventId_ = stored.id + 1;
        }
    }
    types_[stored.id] = std::make_unique<EventDescriptor>(stored);
    nameToId_[stored.name] = stored.id;
    return Result<EventId>::success(stored.id);
}

void EventBus::registerBuiltinEvents() {
    const EventDescriptor builtins[] = {
        {kEngineInitializedEventId, "EngineInitialized", "engine", EventKind::Notification},
        {kEngineShutdownEventId, "EngineShutdown", "engine", EventKind::Notification},
        {kModuleRegisteredEventId, "ModuleRegistered", "engine", EventKind::Notification},
        {kModuleInitializedEventId, "ModuleInitialized", "engine", EventKind::Notification},
        {kModuleInitializationFailedEventId, "ModuleInitializationFailed", "engine", EventKind::Notification},
        {kSceneLoadedEventId, "SceneLoaded", "scene", EventKind::Notification},
        {kSceneUnloadedEventId, "SceneUnloaded", "scene", EventKind::Notification},
        {kAssetImportedEventId, "AssetImported", "assets", EventKind::Notification},
        {kAssetLoadingFailedEventId, "AssetLoadingFailed", "assets", EventKind::Notification},
        {kConfigurationChangedEventId, "ConfigurationChanged", "engine", EventKind::Notification},
        {kResourceDestroyedEventId, "ResourceDestroyed", "engine", EventKind::Notification},
        {kApplicationPausedEventId, "ApplicationPaused", "engine", EventKind::Notification},
        {kApplicationResumedEventId, "ApplicationResumed", "engine", EventKind::Notification},
    };
    for (const auto& descriptor : builtins) {
        // Idempotent: already-registered built-ins are skipped silently.
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if (nameToId_.find(descriptor.name) == nameToId_.end() &&
            types_.find(descriptor.id) == types_.end()) {
            types_[descriptor.id] = std::make_unique<EventDescriptor>(descriptor);
            nameToId_[descriptor.name] = descriptor.id;
            if (descriptor.id >= nextEventId_) {
                nextEventId_ = descriptor.id + 1;
            }
        }
    }
}

const EventDescriptor* EventBus::findEventType(EventId id) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = types_.find(id);
    return it == types_.end() ? nullptr : it->second.get();
}

const EventDescriptor* EventBus::findEventTypeByName(const std::string& name) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = nameToId_.find(name);
    if (it == nameToId_.end()) {
        return nullptr;
    }
    auto found = types_.find(it->second);
    return found == types_.end() ? nullptr : found->second.get();
}

std::vector<EventDescriptor> EventBus::eventTypes() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::vector<EventDescriptor> out;
    out.reserve(types_.size());
    for (const auto& entry : types_) {
        out.push_back(*entry.second);
    }
    std::sort(out.begin(), out.end(), [](const EventDescriptor& a, const EventDescriptor& b) {
        return a.id < b.id;
    });
    return out;
}

Subscription EventBus::subscribe(EventId id, EventHandler handler, SubscriptionOptions options) {
    if (!handler) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::InvalidArgument, ErrorCategory::Event, Severity::Error,
                                        "event handler must not be empty", "events");
        reportError(error);
        return Subscription();
    }
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (shutdown_) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::InvalidState, ErrorCategory::Event, Severity::Error,
                                        "event bus is shut down", "events");
        reportError(error);
        return Subscription();
    }
    if (types_.find(id) == types_.end()) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::NotFound, ErrorCategory::Event, Severity::Error,
                                        "cannot subscribe to unregistered event id " + std::to_string(id),
                                        "events");
        reportError(error);
        return Subscription();
    }
    Subscriber subscriber;
    subscriber.token = nextToken_++;
    subscriber.eventId = id;
    subscriber.handler = std::move(handler);
    subscriber.filter = std::move(options.filter);
    subscriber.priority = options.priority;
    subscriber.once = options.once;
    subscriber.order = nextOrder_++;
    const uint64_t token = subscriber.token;
    subscribers_[id].push_back(std::move(subscriber));
    return Subscription(this, token);
}

Subscription EventBus::subscribeByName(const std::string& name, EventHandler handler,
                                       SubscriptionOptions options) {
    EventId id = kInvalidEventId;
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        auto it = nameToId_.find(name);
        if (it != nameToId_.end()) {
            id = it->second;
        }
    }
    if (id == kInvalidEventId) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::NotFound, ErrorCategory::Event, Severity::Error,
                                        "cannot subscribe to unknown event '" + name + "'", "events");
        reportError(error);
        return Subscription();
    }
    return subscribe(id, std::move(handler), std::move(options));
}

bool EventBus::unsubscribe(uint64_t token) {
    if (token == 0) {
        return false;
    }
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    for (auto& entry : subscribers_) {
        auto& list = entry.second;
        for (auto it = list.begin(); it != list.end(); ++it) {
            if (it->token == token) {
                list.erase(it);
                return true;
            }
        }
    }
    return false;
}

size_t EventBus::subscriberCount(EventId id) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = subscribers_.find(id);
    return it == subscribers_.end() ? 0 : it->second.size();
}

size_t EventBus::totalSubscribers() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    size_t total = 0;
    for (const auto& entry : subscribers_) {
        total += entry.second.size();
    }
    return total;
}

Status EventBus::publish(const Event& event) {
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if (shutdown_) {
            ++droppedCount_;
            Error error = BURHAN_MAKE_ERROR(ErrorCode::InvalidState, ErrorCategory::Event, Severity::Error,
                                            "publish on shut-down event bus: " + event.eventName(), "events");
            reportError(error);
            return Status::failure(error.toString());
        }
        if (types_.find(event.eventId()) == types_.end()) {
            ++droppedCount_;
            Error error = BURHAN_MAKE_ERROR(ErrorCode::NotFound, ErrorCategory::Event, Severity::Error,
                                            "publish of unregistered event '" + event.eventName() + "' (id " +
                                                std::to_string(event.eventId()) + ")",
                                            "events");
            reportError(error);
            return Status::failure(error.toString());
        }
        ++publishedCount_;
        event.setDispatchInfo(++sequence_, monotonicSeconds());
    }
    warnIfUnreflected(event);
    dispatchNow(event);
    return Status::success();
}

void EventBus::warnIfUnreflected(const Event& event) {
    reflect::TypeRegistry* registry = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        registry = registry_;
        if (registry == nullptr) {
            return;
        }
        // One warning per event type: a misconfigured module must not flood
        // the log from a per-frame publish.
        if (!unreflectedWarned_.insert(event.eventId()).second) {
            return;
        }
    }
    if (registry->hasType(event.eventName())) {
        return;
    }
    Error error = BURHAN_MAKE_ERROR(ErrorCode::NotFound, ErrorCategory::Event, Severity::Warning,
                                    "event type '" + event.eventName() +
                                        "' is not declared to the type registry (see reflectEventType)",
                                    kTag);
    reportError(error);
}

Status EventBus::enqueue(std::shared_ptr<const Event> event) {
    if (!event) {
        Error error = BURHAN_MAKE_ERROR(ErrorCode::InvalidArgument, ErrorCategory::Event, Severity::Error,
                                        "cannot enqueue a null event", "events");
        reportError(error);
        return Status::failure(error.toString());
    }
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (shutdown_) {
        ++droppedCount_;
        Error error = BURHAN_MAKE_ERROR(ErrorCode::InvalidState, ErrorCategory::Event, Severity::Error,
                                        "enqueue on shut-down event bus: " + event->eventName(), "events");
        reportError(error);
        return Status::failure(error.toString());
    }
    if (types_.find(event->eventId()) == types_.end()) {
        ++droppedCount_;
        Error error = BURHAN_MAKE_ERROR(ErrorCode::NotFound, ErrorCategory::Event, Severity::Error,
                                        "enqueue of unregistered event '" + event->eventName() + "'", "events");
        reportError(error);
        return Status::failure(error.toString());
    }
    queue_.push(std::move(event));
    ++enqueuedCount_;
    return Status::success();
}

size_t EventBus::dispatchQueued() {
    std::vector<std::shared_ptr<const Event>> pending;
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if (shutdown_) {
            return 0;
        }
        while (!queue_.empty()) {
            pending.push_back(queue_.front());
            queue_.pop();
        }
    }
    for (const auto& event : pending) {
        {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            event->setDispatchInfo(++sequence_, monotonicSeconds());
        }
        dispatchNow(*event);
    }
    return pending.size();
}

size_t EventBus::queuedCount() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return queue_.size();
}

void EventBus::clearQueue() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    while (!queue_.empty()) {
        queue_.pop();
    }
}

Status EventBus::dispatchNow(const Event& event) {
    // Snapshot under lock, invoke outside it. A handler may therefore
    // subscribe, unsubscribe or publish re-entrantly without deadlock,
    // and a subscriber destroyed mid-dispatch is simply absent from the
    // next snapshot (the snapshot itself keeps handlers alive).
    std::vector<Subscriber> snapshot;
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        auto it = subscribers_.find(event.eventId());
        if (it != subscribers_.end()) {
            snapshot = it->second;
        }
    }
    std::sort(snapshot.begin(), snapshot.end(), [](const Subscriber& a, const Subscriber& b) {
        if (a.priority != b.priority) {
            return a.priority > b.priority;
        }
        return a.order < b.order;
    });

    for (const auto& subscriber : snapshot) {
        bool accepted = true;
        if (subscriber.filter) {
            try {
                accepted = subscriber.filter(event);
            } catch (const std::exception& error) {
                Error filterError = BURHAN_MAKE_ERROR(ErrorCode::Internal, ErrorCategory::Event,
                                                      Severity::Error,
                                                      std::string("event filter threw: ") + error.what(),
                                                      "events");
                reportError(filterError);
                accepted = false;
            } catch (...) {
                Error filterError = BURHAN_MAKE_ERROR(ErrorCode::Internal, ErrorCategory::Event,
                                                      Severity::Error, "event filter threw (unknown)", "events");
                reportError(filterError);
                accepted = false;
            }
        }
        if (!accepted) {
            continue;
        }
        Status result;
        try {
            result = subscriber.handler(event);
        } catch (const std::exception& error) {
            result = Status::failure(std::string("event handler threw: ") + error.what());
        } catch (...) {
            result = Status::failure("event handler threw (unknown exception)");
        }
        if (!result.ok) {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            ++failedCount_;
            Error handlerError = BURHAN_MAKE_ERROR(ErrorCode::Internal, ErrorCategory::Event, Severity::Error,
                                                   result.error, "events")
                                     .withContext("handler for '" + event.eventName() + "'");
            reportError(handlerError);
        }
        if (subscriber.once) {
            unsubscribe(subscriber.token);
        }
    }
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        ++dispatchedCount_;
    }
    return Status::success();
}

EventBus::Stats EventBus::stats() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    Stats stats;
    stats.published = publishedCount_;
    stats.dispatched = dispatchedCount_;
    stats.failed = failedCount_;
    stats.dropped = droppedCount_;
    stats.enqueued = enqueuedCount_;
    stats.eventTypes = types_.size();
    stats.queued = queue_.size();
    size_t total = 0;
    for (const auto& entry : subscribers_) {
        total += entry.second.size();
    }
    stats.subscribers = total;
    return stats;
}

std::string EventBus::diagnostics() const {
    const Stats stats = this->stats();
    std::ostringstream os;
    os << "EventBus{types=" << stats.eventTypes << ", subscribers=" << stats.subscribers
       << ", published=" << stats.published << ", dispatched=" << stats.dispatched
       << ", failed=" << stats.failed << ", dropped=" << stats.dropped
       << ", enqueued=" << stats.enqueued << ", queued=" << stats.queued
       << ", shutdown=" << (isShutdown() ? "yes" : "no") << "}";
    return os.str();
}

void EventBus::shutdown() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    shutdown_ = true;
    subscribers_.clear();
    while (!queue_.empty()) {
        queue_.pop();
    }
}

bool EventBus::isShutdown() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return shutdown_;
}

Subscription::~Subscription() {
    unsubscribe();
}

void Subscription::unsubscribe() {
    if (bus_ != nullptr && token_ != 0) {
        bus_->unsubscribe(token_);
    }
    bus_ = nullptr;
    token_ = 0;
}

Result<void> reflectEventType(reflect::TypeRegistry& registry, const EventDescriptor& descriptor,
                              const std::string& module) {
    if (descriptor.name.empty() || descriptor.id == kInvalidEventId) {
        // The caller reports this through its ErrorReporter; the registry is never asked to report.
        return Result<void>::failure(BURHAN_MAKE_ERROR(ErrorCode::InvalidArgument, ErrorCategory::Event,
                                                       Severity::Error,
                                                       "cannot reflect an event type without an id and name",
                                                       kTag));
    }
    reflect::TypeInfo info;
    info.name = descriptor.name;
    info.category = descriptor.category;
    info.moduleName = module;
    info.description = std::string("Event (") + eventKindName(descriptor.kind) + ")";
    info.attributes.push_back({"eventId", std::to_string(descriptor.id)});
    info.attributes.push_back({"kind", eventKindName(descriptor.kind)});
    const Expected<reflect::TypeId> registered = registry.registerType(std::move(info));
    if (!registered) {
        return Result<void>::failure(BURHAN_MAKE_ERROR(ErrorCode::InvalidArgument, ErrorCategory::Event,
                                                       Severity::Error,
                                                       "event type '" + descriptor.name +
                                                           "' could not be reflected: " + registered.status().error,
                                                       kTag));
    }
    return Result<void>::success();
}

}  // namespace burhan
