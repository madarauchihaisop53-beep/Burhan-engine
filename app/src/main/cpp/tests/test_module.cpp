// Module system tests: registration, dependency graph resolution, dependency-aware
// initialization with rollback, reverse-order teardown and the lifecycle contract.
//
// These tests pin the behaviour documented in docs/MODULE_REGISTRY.md. They run on the
// host with no GPU, no device and no other engine system — the module host is
// independently testable by design.

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "module/module_graph.hpp"
#include "module/module_host.hpp"
#include "module/module_registry.hpp"
#include "test_framework.hpp"

using namespace burhan;

namespace {

// Records lifecycle events into a caller-owned vector, so a test can assert the exact
// interleaving of initialize/shutdown across modules.
struct FakeModule {
    std::vector<std::string>* events = nullptr;
    std::string name;
    int initFailuresLeft = 0;     // remaining initialize() calls that return failure
    int initThrowsLeft = 0;       // remaining initialize() calls that throw
    int shutdownThrowsLeft = 0;   // remaining shutdown() calls that throw
    std::string failureMessage = "forced failure";
    int initCalls = 0;
    int shutdownCalls = 0;
};

Status fakeInitialize(void* context) {
    auto* module = static_cast<FakeModule*>(context);
    ++module->initCalls;
    if (module->events != nullptr) {
        module->events->push_back("initialize:" + module->name);
    }
    if (module->initThrowsLeft > 0) {
        --module->initThrowsLeft;
        throw std::runtime_error("injected exception");
    }
    if (module->initFailuresLeft > 0) {
        --module->initFailuresLeft;
        return Status::failure(module->failureMessage);
    }
    return Status::success();
}

void fakeShutdown(void* context) {
    auto* module = static_cast<FakeModule*>(context);
    ++module->shutdownCalls;
    if (module->events != nullptr) {
        module->events->push_back("shutdown:" + module->name);
    }
    if (module->shutdownThrowsLeft > 0) {
        --module->shutdownThrowsLeft;
        throw std::runtime_error("injected shutdown exception");
    }
}

Status noopInitialize(void*) { return Status::success(); }
void noopShutdown(void*) {}

ModuleDescriptor makeDescriptor(const std::string& name, std::vector<std::string> dependencies, void* context) {
    ModuleDescriptor descriptor;
    descriptor.name = name;
    descriptor.dependencies = std::move(dependencies);
    descriptor.initialize = &fakeInitialize;
    descriptor.shutdown = &fakeShutdown;
    descriptor.context = context;
    return descriptor;
}

ModuleDescriptor makeNoopDescriptor(const std::string& name, std::vector<std::string> dependencies = {}) {
    ModuleDescriptor descriptor;
    descriptor.name = name;
    descriptor.dependencies = std::move(dependencies);
    descriptor.initialize = &noopInitialize;
    descriptor.shutdown = &noopShutdown;
    return descriptor;
}

std::string join(const std::vector<std::string>& items, const char* separator) {
    std::string result;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i != 0) {
            result += separator;
        }
        result += items[i];
    }
    return result;
}

std::vector<ModuleDependencyNode> nodesOf(std::initializer_list<std::pair<std::string, std::vector<std::string>>> items) {
    std::vector<ModuleDependencyNode> nodes;
    for (const auto& [name, dependencies] : items) {
        nodes.push_back(ModuleDependencyNode{name, dependencies});
    }
    return nodes;
}

std::vector<ModuleDependencyNode> nodesOf(const std::vector<std::pair<std::string, std::vector<std::string>>>& items) {
    std::vector<ModuleDependencyNode> nodes;
    for (const auto& [name, dependencies] : items) {
        nodes.push_back(ModuleDependencyNode{name, dependencies});
    }
    return nodes;
}

}  // namespace

// ---------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------

TEST(module_registry_registers_a_valid_module) {
    ModuleRegistry registry;
    FakeModule module;
    module.name = "core";
    ModuleDescriptor descriptor = makeDescriptor("core", {}, &module);
    descriptor.displayName = "Engine Core";
    descriptor.version = "1.0.0";
    EXPECT_TRUE(registry.registerModule(std::move(descriptor)));
    EXPECT_EQ(static_cast<size_t>(1), registry.size());
    EXPECT_TRUE(registry.contains("core"));

    const auto info = registry.find("core");
    EXPECT_TRUE(info.has_value());
    if (info) {
        EXPECT_STREQ("core", info->descriptor.name);
        EXPECT_STREQ("Engine Core", info->descriptor.displayName);
        EXPECT_STREQ("1.0.0", info->descriptor.version);
        EXPECT_EQ(ModuleState::Registered, info->state);
        EXPECT_STREQ("", info->lastError);
        EXPECT_EQ(0u, info->initCalls);
    }
}

TEST(module_registry_defaults_display_name_to_name) {
    ModuleRegistry registry;
    EXPECT_TRUE(registry.registerModule(makeNoopDescriptor("memory")));
    const auto info = registry.find("memory");
    EXPECT_TRUE(info.has_value());
    if (info) {
        EXPECT_STREQ("memory", info->descriptor.displayName);
    }
}

TEST(module_registry_duplicate_registration_is_rejected) {
    ModuleRegistry registry;
    EXPECT_TRUE(registry.registerModule(makeNoopDescriptor("core")));
    const Status result = registry.registerModule(makeNoopDescriptor("core"));
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(result.error.find("already registered") != std::string::npos);
    EXPECT_EQ(static_cast<size_t>(1), registry.size());
}

TEST(module_registry_invalid_module_names_are_rejected) {
    ModuleRegistry registry;
    const char* invalid[] = {"", "Bad", "-bad", ".bad", "_bad", "a b", "a/b", "a\\b", "a:b",
                             "CORE", "mod\nname", "name;drop"};
    for (const char* name : invalid) {
        const Status result = registry.registerModule(makeNoopDescriptor(name));
        EXPECT_FALSE(result.ok);
        EXPECT_TRUE(result.error.find("invalid module descriptor") != std::string::npos);
    }
    std::string tooLong(65, 'a');
    EXPECT_FALSE(registry.registerModule(makeNoopDescriptor(tooLong)).ok);
    // 64 characters is the boundary and must register.
    std::string exactly64(64, 'a');
    EXPECT_TRUE(registry.registerModule(makeNoopDescriptor(exactly64)).ok);
    // Dot separators and digits are allowed.
    EXPECT_TRUE(registry.registerModule(makeNoopDescriptor("rhi.gl-es_3.0")).ok);
}

TEST(module_registry_invalid_descriptor_is_rejected_with_joined_message) {
    ModuleRegistry registry;
    ModuleDescriptor descriptor;  // no name, no initialize
    const Status result = registry.registerModule(std::move(descriptor));
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(result.error.find("invalid name") != std::string::npos);
    EXPECT_TRUE(result.error.find("no initialize function") != std::string::npos);
}

TEST(module_registry_missing_metadata_fields_still_register) {
    // Only `name` and `initialize` are mandatory; displayName/version are optional.
    ModuleRegistry registry;
    ModuleDescriptor descriptor;
    descriptor.name = "platform";
    descriptor.initialize = &noopInitialize;
    EXPECT_TRUE(registry.registerModule(std::move(descriptor)));
}

TEST(module_registry_empty_and_duplicate_dependencies_are_rejected) {
    ModuleRegistry registry;
    ModuleDescriptor descriptor = makeNoopDescriptor("app", {""});
    EXPECT_FALSE(registry.registerModule(std::move(descriptor)).ok);

    ModuleDescriptor duplicate = makeNoopDescriptor("app", {"core", "core"});
    const Status result = registry.registerModule(std::move(duplicate));
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(result.error.find("more than once") != std::string::npos);

    // Dependencies on modules that do not exist yet are legal (registration order may vary).
    ModuleDescriptor pending = makeNoopDescriptor("app", {"ghost"});
    EXPECT_TRUE(registry.registerModule(std::move(pending)));
}

TEST(module_registry_invalid_dependency_name_is_rejected) {
    ModuleRegistry registry;
    ModuleDescriptor descriptor = makeNoopDescriptor("app", {"Bad Name"});
    const Status result = registry.registerModule(std::move(descriptor));
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(result.error.find("not a valid module name") != std::string::npos);
}

TEST(module_registry_lookup_and_names) {
    ModuleRegistry registry;
    EXPECT_TRUE(registry.registerModule(makeNoopDescriptor("b_mod")));
    EXPECT_TRUE(registry.registerModule(makeNoopDescriptor("a_mod")));
    EXPECT_FALSE(registry.find("missing").has_value());
    EXPECT_EQ(static_cast<size_t>(2), registry.size());
    // Registration order is preserved for deterministic iteration.
    EXPECT_STREQ("b_mod, a_mod", join(registry.names(), ", "));
}

TEST(module_registry_many_independent_modules) {
    ModuleRegistry registry;
    for (int i = 0; i < 64; ++i) {
        const std::string name = "mod_" + std::to_string(i);
        EXPECT_TRUE(registry.registerModule(makeNoopDescriptor(name)));
    }
    EXPECT_EQ(static_cast<size_t>(64), registry.size());
    const ModuleDependencyResolution resolution = resolveModuleDependencies(registry.dependencyNodes());
    EXPECT_TRUE(resolution.ok);
    EXPECT_EQ(static_cast<size_t>(64), resolution.order.size());
}

TEST(module_registry_unregister_registered_module) {
    ModuleRegistry registry;
    EXPECT_TRUE(registry.registerModule(makeNoopDescriptor("a")));
    EXPECT_TRUE(registry.registerModule(makeNoopDescriptor("b", {"a"})));
    // Unregistering a depended-on module is refused while the dependent is registered.
    const Status blocked = registry.unregisterModule("a");
    EXPECT_FALSE(blocked.ok);
    EXPECT_TRUE(blocked.error.find("b") != std::string::npos);
    // Unregister the dependent first, then the dependency.
    EXPECT_TRUE(registry.unregisterModule("b"));
    EXPECT_TRUE(registry.unregisterModule("a"));
    EXPECT_EQ(static_cast<size_t>(0), registry.size());
    EXPECT_FALSE(registry.contains("a"));
}

TEST(module_registry_unregister_unknown_module_fails) {
    ModuleRegistry registry;
    const Status result = registry.unregisterModule("ghost");
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(result.error.find("not registered") != std::string::npos);
}

TEST(module_registry_lock_rejects_registration_and_unregistration) {
    ModuleRegistry registry;
    EXPECT_TRUE(registry.registerModule(makeNoopDescriptor("a")));
    registry.lock();
    EXPECT_TRUE(registry.locked());
    const Status result = registry.registerModule(makeNoopDescriptor("b"));
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(result.error.find("locked") != std::string::npos);
    EXPECT_FALSE(registry.unregisterModule("a").ok);
    // Locking is idempotent.
    registry.lock();
    EXPECT_TRUE(registry.locked());
}

TEST(module_host_rejects_registration_after_initialization) {
    ModuleHost host;
    FakeModule module;
    module.name = "a";
    EXPECT_TRUE(host.registerModule(makeDescriptor("a", {}, &module)));
    const ModuleInitReport report = host.initializeAll();
    EXPECT_TRUE(report.success);
    const Status late = host.registerModule(makeNoopDescriptor("late"));
    EXPECT_FALSE(late.ok);
    EXPECT_TRUE(late.error.find("locked") != std::string::npos);
    EXPECT_FALSE(host.unregisterModule("a").ok);
}

TEST(module_registry_concurrent_queries_are_safe) {
    // TSan exercises this too: several threads read while the registry is queried.
    ModuleRegistry registry;
    for (int i = 0; i < 16; ++i) {
        EXPECT_TRUE(registry.registerModule(makeNoopDescriptor(("mod_" + std::to_string(i)).c_str())));
    }
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&registry, &failures, t] {
            for (int i = 0; i < 400; ++i) {
                const auto info = registry.find("mod_7");
                if (!info || info->descriptor.name != "mod_7") {
                    ++failures;
                }
                if (registry.size() != 16) {
                    ++failures;
                }
                (void)registry.snapshot();
                (void)t;
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    EXPECT_EQ(0, failures.load());
}

TEST(module_state_names_are_stable) {
    EXPECT_STREQ("Registered", moduleStateName(ModuleState::Registered));
    EXPECT_STREQ("Initializing", moduleStateName(ModuleState::Initializing));
    EXPECT_STREQ("Ready", moduleStateName(ModuleState::Ready));
    EXPECT_STREQ("Failed", moduleStateName(ModuleState::Failed));
    EXPECT_STREQ("Skipped", moduleStateName(ModuleState::Skipped));
    EXPECT_STREQ("Shutdown", moduleStateName(ModuleState::Shutdown));
    EXPECT_STREQ("Unknown", moduleStateName(static_cast<ModuleState>(99)));
}

// ---------------------------------------------------------------------------
// Dependency resolution (module_graph.hpp, exercised directly)
// ---------------------------------------------------------------------------

TEST(module_graph_single_dependency_orders_dependency_first) {
    const auto resolution = resolveModuleDependencies(nodesOf({{"b", {"a"}}, {"a", {}}}));
    EXPECT_TRUE(resolution.ok);
    EXPECT_STREQ("a, b", join(resolution.order, ", "));
}

TEST(module_graph_multiple_dependencies_all_precede_dependent) {
    const auto resolution = resolveModuleDependencies(
        nodesOf({{"app", {"render", "audio"}}, {"render", {"core"}}, {"audio", {"core"}}, {"core", {}}}));
    EXPECT_TRUE(resolution.ok);
    EXPECT_STREQ("core, audio, render, app", join(resolution.order, ", "));
}

TEST(module_graph_multi_level_chain_is_respected) {
    const auto resolution = resolveModuleDependencies(nodesOf({{"d", {"c"}}, {"c", {"b"}}, {"b", {"a"}}, {"a", {}}}));
    EXPECT_TRUE(resolution.ok);
    EXPECT_STREQ("a, b, c, d", join(resolution.order, ", "));
}

TEST(module_graph_diamond_orders_both_branches) {
    const auto resolution = resolveModuleDependencies(
        nodesOf({{"d", {"b", "c"}}, {"b", {"a"}}, {"c", {"a"}}, {"a", {}}}));
    EXPECT_TRUE(resolution.ok);
    // Deterministic: among the ready modules, the lexicographically smallest name runs first.
    EXPECT_STREQ("a, b, c, d", join(resolution.order, ", "));
    EXPECT_EQ(resolution.order.size(), static_cast<size_t>(4));
}

TEST(module_graph_independent_modules_use_deterministic_order) {
    const auto resolution = resolveModuleDependencies(nodesOf({{"zeta", {}}, {"alpha", {}}, {"middle", {}}}));
    EXPECT_TRUE(resolution.ok);
    EXPECT_STREQ("alpha, middle, zeta", join(resolution.order, ", "));
}

TEST(module_graph_order_is_stable_when_registration_order_changes) {
    const std::vector<std::pair<std::string, std::vector<std::string>>> registrationA = {
        {"zeta", {}}, {"alpha", {}}, {"middle", {}}, {"reader", {"alpha"}}, {"gamma", {}},
    };
    std::vector<std::pair<std::string, std::vector<std::string>>> registrationB = {
        {"gamma", {}}, {"zeta", {}}, {"reader", {"alpha"}}, {"alpha", {}}, {"middle", {}},
    };
    const auto first = resolveModuleDependencies(nodesOf(registrationA));
    const auto second = resolveModuleDependencies(nodesOf(registrationB));
    EXPECT_TRUE(first.ok);
    EXPECT_TRUE(second.ok);
    EXPECT_STREQ(join(first.order, ", "), join(second.order, ", "));
}

TEST(module_graph_empty_registry_resolves_to_empty_order) {
    const auto resolution = resolveModuleDependencies({});
    EXPECT_TRUE(resolution.ok);
    EXPECT_TRUE(resolution.order.empty());
}

TEST(module_graph_missing_dependency_is_reported) {
    const auto resolution = resolveModuleDependencies(nodesOf({{"app", {"ghost"}}, {"core", {}}}));
    EXPECT_FALSE(resolution.ok);
    EXPECT_TRUE(resolution.order.empty());
    EXPECT_EQ(static_cast<size_t>(1), resolution.missingDependencies.size());
    EXPECT_TRUE(resolution.missingDependencies.front().find("'app'") != std::string::npos);
    EXPECT_TRUE(resolution.missingDependencies.front().find("'ghost'") != std::string::npos);
}

TEST(module_graph_circular_dependency_is_detected_and_reported) {
    const auto resolution = resolveModuleDependencies(nodesOf({{"a", {"b"}}, {"b", {"a"}}, {"free", {}}}));
    EXPECT_FALSE(resolution.ok);
    EXPECT_TRUE(resolution.order.empty());
    EXPECT_STREQ("a, b", join(resolution.circularModules, ", "));
    EXPECT_TRUE(resolution.cyclePath.find('a') != std::string::npos);
    EXPECT_TRUE(resolution.cyclePath.find("->") != std::string::npos);
    EXPECT_TRUE(!resolution.cyclePath.empty());
}

TEST(module_graph_three_way_cycle_is_detected) {
    const auto resolution = resolveModuleDependencies(nodesOf({{"a", {"c"}}, {"b", {"a"}}, {"c", {"b"}}}));
    EXPECT_FALSE(resolution.ok);
    EXPECT_EQ(static_cast<size_t>(3), resolution.circularModules.size());
    EXPECT_TRUE(!resolution.cyclePath.empty());
}

TEST(module_graph_downstream_of_cycle_is_reported_not_ordered) {
    const auto resolution = resolveModuleDependencies(
        nodesOf({{"a", {"b"}}, {"b", {"a"}}, {"victim", {"a"}}, {"free", {}}}));
    EXPECT_FALSE(resolution.ok);
    EXPECT_STREQ("a, b, victim", join(resolution.circularModules, ", "));
}

TEST(module_graph_self_dependency_is_rejected) {
    const auto resolution = resolveModuleDependencies(nodesOf({{"solo", {"solo"}}}));
    EXPECT_FALSE(resolution.ok);
    EXPECT_EQ(static_cast<size_t>(1), resolution.declarationErrors.size());
    EXPECT_TRUE(resolution.declarationErrors.front().find("depends on itself") != std::string::npos);
}

TEST(module_graph_duplicate_module_and_duplicate_dependency_are_rejected) {
    const auto duplicateModule = resolveModuleDependencies(nodesOf({{"a", {}}, {"a", {}}}));
    EXPECT_FALSE(duplicateModule.ok);
    EXPECT_TRUE(join(duplicateModule.declarationErrors, "; ").find("duplicate module") != std::string::npos);

    const auto duplicateDependency = resolveModuleDependencies(nodesOf({{"a", {}}, {"b", {"a", "a"}}}));
    EXPECT_FALSE(duplicateDependency.ok);
    EXPECT_TRUE(join(duplicateDependency.declarationErrors, "; ").find("more than once") != std::string::npos);

    const auto emptyDependency = resolveModuleDependencies(nodesOf({{"b", {""}}}));
    EXPECT_FALSE(emptyDependency.ok);
    EXPECT_TRUE(join(emptyDependency.declarationErrors, "; ").find("empty dependency") != std::string::npos);
}

// ---------------------------------------------------------------------------
// Initialization
// ---------------------------------------------------------------------------

TEST(module_host_initializes_all_modules_in_dependency_order) {
    std::vector<std::string> events;
    FakeModule core, render, app;
    core.events = &events; core.name = "core";
    render.events = &events; render.name = "render";
    app.events = &events; app.name = "app";

    ModuleHost host;
    EXPECT_TRUE(host.registerModule(makeDescriptor("core", {}, &core)));
    EXPECT_TRUE(host.registerModule(makeDescriptor("render", {"core"}, &render)));
    EXPECT_TRUE(host.registerModule(makeDescriptor("app", {"render"}, &app)));

    const ModuleInitReport report = host.initializeAll();
    EXPECT_TRUE(report.success);
    EXPECT_STREQ("core, render, app", join(report.dependencyOrder, ", "));
    EXPECT_STREQ("core, render, app", join(report.initialized, ", "));
    EXPECT_STREQ("initialize:core, initialize:render, initialize:app", join(events, ", "));
    EXPECT_TRUE(host.fullyInitialized());
    EXPECT_EQ(ModuleState::Ready, host.moduleState("core"));
    EXPECT_EQ(ModuleState::Ready, host.moduleState("render"));
    EXPECT_EQ(ModuleState::Ready, host.moduleState("app"));
    EXPECT_EQ(1, core.initCalls);
    EXPECT_EQ(1, render.initCalls);
    EXPECT_EQ(1, app.initCalls);
}

TEST(module_host_diamond_initialization_order_is_deterministic) {
    std::vector<std::string> events;
    FakeModule a, b, c, d;
    a.events = &events; a.name = "a";
    b.events = &events; b.name = "b";
    c.events = &events; c.name = "c";
    d.events = &events; d.name = "d";

    ModuleHost host;
    host.registerModule(makeDescriptor("d", {"b", "c"}, &d));
    host.registerModule(makeDescriptor("a", {}, &a));
    host.registerModule(makeDescriptor("c", {"a"}, &c));
    host.registerModule(makeDescriptor("b", {"a"}, &b));

    const ModuleInitReport report = host.initializeAll();
    EXPECT_TRUE(report.success);
    EXPECT_STREQ("a, b, c, d", join(report.dependencyOrder, ", "));
    EXPECT_STREQ("initialize:a, initialize:b, initialize:c, initialize:d", join(events, ", "));
}

TEST(module_host_initialize_failure_fails_dependent_and_skips_it) {
    std::vector<std::string> events;
    FakeModule base, bad, dependent;
    base.events = &events; base.name = "base";
    bad.events = &events; bad.name = "bad"; bad.initFailuresLeft = 1; bad.failureMessage = "shader compiler exploded";
    dependent.events = &events; dependent.name = "dependent";

    ModuleHost host;
    host.registerModule(makeDescriptor("base", {}, &base));
    host.registerModule(makeDescriptor("bad", {"base"}, &bad));
    host.registerModule(makeDescriptor("dependent", {"bad"}, &dependent));

    const ModuleInitReport report = host.initializeAll();
    EXPECT_FALSE(report.success);
    EXPECT_STREQ("base", join(report.initialized, ", "));
    EXPECT_STREQ("base", join(report.rolledBack, ", "));
    EXPECT_EQ(static_cast<size_t>(1), report.failures.size());
    EXPECT_STREQ("bad", report.failures.front().module);
    EXPECT_STREQ("shader compiler exploded", report.failures.front().message);
    EXPECT_STREQ("dependent", join(report.skipped, ", "));
    EXPECT_EQ(ModuleState::Failed, host.moduleState("bad"));
    EXPECT_EQ(ModuleState::Skipped, host.moduleState("dependent"));
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("base"));
    EXPECT_TRUE(host.moduleLastError("bad").has_value());
    EXPECT_TRUE(host.moduleLastError("bad").value().find("shader compiler exploded") != std::string::npos);
}

TEST(module_host_failure_rolls_back_initialized_modules_in_reverse_dependency_order) {
    std::vector<std::string> events;
    FakeModule base, bad, dependent;
    base.events = &events; base.name = "base";
    bad.events = &events; bad.name = "bad"; bad.initFailuresLeft = 1;
    dependent.events = &events; dependent.name = "dependent";

    ModuleHost host;
    host.registerModule(makeDescriptor("base", {}, &base));
    host.registerModule(makeDescriptor("bad", {"base"}, &bad));
    host.registerModule(makeDescriptor("dependent", {"bad"}, &dependent));

    const ModuleInitReport report = host.initializeAll();
    EXPECT_FALSE(report.success);
    // Rollback tears down `base` (the only module that reached Ready) exactly once.
    EXPECT_STREQ("base", join(report.rolledBack, ", "));
    EXPECT_EQ(1, base.shutdownCalls);
    EXPECT_EQ(0, bad.shutdownCalls);   // never initialized: shutdown must not run
    EXPECT_EQ(0, dependent.shutdownCalls);  // never attempted
    // Events: initialize:base, initialize:bad, then rollback shutdown:base. `dependent` never runs.
    EXPECT_STREQ("initialize:base, initialize:bad, shutdown:base", join(events, ", "));
    EXPECT_TRUE(!host.moduleLastError("dependent").value().empty());
}

TEST(module_host_failure_rolls_back_independent_ready_modules_too) {
    std::vector<std::string> events;
    FakeModule a, independent, bad;
    a.events = &events; a.name = "a";
    independent.events = &events; independent.name = "independent";
    bad.events = &events; bad.name = "bad"; bad.initFailuresLeft = 1; bad.failureMessage = "no way";

    ModuleHost host;
    host.registerModule(makeDescriptor("a", {}, &a));
    host.registerModule(makeDescriptor("independent", {}, &independent));
    host.registerModule(makeDescriptor("bad", {"a"}, &bad));

    const ModuleInitReport report = host.initializeAll();
    EXPECT_FALSE(report.success);
    // All modules that reached Ready in this call are rolled back, in reverse order.
    EXPECT_STREQ("independent, a", join(report.rolledBack, ", "));
    EXPECT_EQ(1, independent.shutdownCalls);
    EXPECT_EQ(1, a.shutdownCalls);
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("a"));
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("independent"));
    EXPECT_EQ(ModuleState::Failed, host.moduleState("bad"));
}

TEST(module_host_rollback_continues_past_a_shutdown_failure) {
    std::vector<std::string> events;
    FakeModule a, independent, bad;
    a.events = &events; a.name = "a";
    independent.events = &events; independent.name = "independent"; independent.shutdownThrowsLeft = 1;
    bad.events = &events; bad.name = "bad"; bad.initFailuresLeft = 1;

    ModuleHost host;
    host.registerModule(makeDescriptor("a", {}, &a));
    host.registerModule(makeDescriptor("independent", {}, &independent));
    host.registerModule(makeDescriptor("bad", {"a"}, &bad));

    const ModuleInitReport report = host.initializeAll();
    EXPECT_FALSE(report.success);
    // The rollback shuts `independent` down first; its shutdown throws, yet `a` is still torn down.
    EXPECT_STREQ("a", join(report.rolledBack, ", "));
    EXPECT_EQ(static_cast<size_t>(1), report.cleanupFailures.size());
    EXPECT_STREQ("independent", report.cleanupFailures.front().module);
    EXPECT_EQ(1, a.shutdownCalls);
    // The module whose rollback teardown failed stays Ready for the lifecycle's shutdownAll() to retry.
    EXPECT_EQ(ModuleState::Ready, host.moduleState("independent"));
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("a"));
    const ModuleShutdownReport retry = host.shutdownAll();
    EXPECT_TRUE(retry.success);
    EXPECT_STREQ("independent", join(retry.shutdownOrder, ", "));
    EXPECT_EQ(2, independent.shutdownCalls);
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("independent"));
}

TEST(module_host_initialize_exception_is_reported_as_failure) {
    std::vector<std::string> events;
    FakeModule bad;
    bad.events = &events; bad.name = "bad"; bad.initThrowsLeft = 1;

    ModuleHost host;
    host.registerModule(makeDescriptor("bad", {}, &bad));

    const ModuleInitReport report = host.initializeAll();
    EXPECT_FALSE(report.success);
    EXPECT_EQ(static_cast<size_t>(1), report.failures.size());
    EXPECT_STREQ("bad", report.failures.front().module);
    EXPECT_TRUE(report.failures.front().message.find("injected exception") != std::string::npos);
    EXPECT_EQ(ModuleState::Failed, host.moduleState("bad"));
}

TEST(module_host_repeated_initialize_when_ready_is_a_no_op) {
    std::vector<std::string> events;
    FakeModule a;
    a.events = &events; a.name = "a";

    ModuleHost host;
    host.registerModule(makeDescriptor("a", {}, &a));

    const ModuleInitReport first = host.initializeAll();
    const ModuleInitReport second = host.initializeAll();
    EXPECT_TRUE(first.success);
    EXPECT_TRUE(second.success);
    EXPECT_TRUE(second.alreadyInitialized);
    EXPECT_EQ(1, a.initCalls);  // initialize() must not run twice
}

TEST(module_host_retries_a_fresh_attempt_after_failure) {
    std::vector<std::string> events;
    FakeModule base, bad, dependent;
    base.events = &events; base.name = "base";
    bad.events = &events; bad.name = "bad"; bad.initFailuresLeft = 1;
    dependent.events = &events; dependent.name = "dependent";

    ModuleHost host;
    host.registerModule(makeDescriptor("base", {}, &base));
    host.registerModule(makeDescriptor("bad", {"base"}, &bad));
    host.registerModule(makeDescriptor("dependent", {"bad"}, &dependent));

    const ModuleInitReport first = host.initializeAll();
    EXPECT_FALSE(first.success);
    // Retry after the cause is fixed: the whole attempt is repeated cleanly.
    const ModuleInitReport second = host.initializeAll();
    EXPECT_TRUE(second.success);
    EXPECT_TRUE(host.fullyInitialized());
    EXPECT_EQ(ModuleState::Ready, host.moduleState("base"));
    EXPECT_EQ(ModuleState::Ready, host.moduleState("bad"));
    EXPECT_EQ(ModuleState::Ready, host.moduleState("dependent"));
    EXPECT_EQ(2, base.initCalls);
    EXPECT_EQ(2, bad.initCalls);
    EXPECT_EQ(1, dependent.initCalls);  // Skipped on the failed attempt: initialized once, on retry
}

TEST(module_host_blocked_by_dependency_failure_reports_reason) {
    std::vector<std::string> events;
    FakeModule bad, dependent;
    bad.events = &events; bad.name = "bad"; bad.initFailuresLeft = 1;
    dependent.events = &events; dependent.name = "dependent";

    ModuleHost host;
    host.registerModule(makeDescriptor("bad", {}, &bad));
    host.registerModule(makeDescriptor("dependent", {"bad"}, &dependent));

    host.initializeAll();
    const auto error = host.moduleLastError("dependent");
    EXPECT_TRUE(error.has_value());
    if (error) {
        EXPECT_TRUE(error->find("bad") != std::string::npos);
        EXPECT_TRUE(error->find("Skipped") != std::string::npos || error->find("Failed") != std::string::npos);
    }
}

TEST(module_host_resolution_failure_keeps_everything_registered) {
    std::vector<std::string> events;
    FakeModule a, b;
    a.events = &events; a.name = "a";
    b.events = &events; b.name = "b";

    ModuleHost host;
    host.registerModule(makeDescriptor("a", {"b"}, &a));
    host.registerModule(makeDescriptor("b", {"a"}, &b));

    const ModuleInitReport report = host.initializeAll();
    EXPECT_FALSE(report.success);
    EXPECT_TRUE(!report.orderError.empty());
    EXPECT_TRUE(report.initialized.empty());
    EXPECT_EQ(ModuleState::Registered, host.moduleState("a"));
    EXPECT_EQ(ModuleState::Registered, host.moduleState("b"));
    EXPECT_EQ(0, a.initCalls);
    EXPECT_EQ(0, b.initCalls);
    EXPECT_STREQ("a, b", join(report.resolution.circularModules, ", "));
    EXPECT_TRUE(!report.resolution.cyclePath.empty());
}

TEST(module_host_missing_dependency_prevents_any_initialization) {
    std::vector<std::string> events;
    FakeModule app, core;
    app.events = &events; app.name = "app";
    core.events = &events; core.name = "core";

    ModuleHost host;
    host.registerModule(makeDescriptor("core", {}, &core));
    host.registerModule(makeDescriptor("app", {"ghost"}, &app));

    const ModuleInitReport report = host.initializeAll();
    EXPECT_FALSE(report.success);
    EXPECT_TRUE(report.orderError.find("ghost") != std::string::npos);
    EXPECT_EQ(ModuleState::Registered, host.moduleState("core"));
    EXPECT_EQ(0, core.initCalls);
}

TEST(module_host_resolution_failure_does_not_initialize_independent_modules) {
    // All-or-nothing: an invalid graph must not run any module, not even the valid ones.
    FakeModule fine;
    fine.name = "fine";

    ModuleHost host;
    host.registerModule(makeDescriptor("fine", {}, &fine));
    host.registerModule(makeNoopDescriptor("cycle_a", {"cycle_b"}));
    host.registerModule(makeNoopDescriptor("cycle_b", {"cycle_a"}));

    const ModuleInitReport report = host.initializeAll();
    EXPECT_FALSE(report.success);
    EXPECT_EQ(ModuleState::Registered, host.moduleState("fine"));
    EXPECT_EQ(0, fine.initCalls);
}

TEST(module_host_resolution_retry_after_registration_failure_stays_locked) {
    FakeModule a;
    a.name = "a";
    ModuleHost host;
    host.registerModule(makeDescriptor("a", {}, &a));
    EXPECT_TRUE(host.initializeAll().success);
    // Even after a (failed) shutdown path, the registry stays locked for its lifetime.
    EXPECT_TRUE(host.shutdownAll().success);
    EXPECT_FALSE(host.registerModule(makeNoopDescriptor("late")).ok);
}

TEST(module_host_dry_run_resolution_does_not_initialize_anything) {
    std::vector<std::string> events;
    FakeModule a, b;
    a.events = &events; a.name = "a";
    b.events = &events; b.name = "b";

    ModuleHost host;
    host.registerModule(makeDescriptor("a", {}, &a));
    host.registerModule(makeDescriptor("b", {"a"}, &b));

    const ModuleDependencyResolution resolution = host.resolution();
    EXPECT_TRUE(resolution.ok);
    EXPECT_STREQ("a, b", join(resolution.order, ", "));
    EXPECT_EQ(ModuleState::Registered, host.moduleState("a"));
    EXPECT_EQ(0, a.initCalls);
    EXPECT_TRUE(events.empty());
}

TEST(module_host_empty_registry_initializes_and_shuts_down_cleanly) {
    ModuleHost host;
    const ModuleInitReport init = host.initializeAll();
    EXPECT_TRUE(init.success);
    EXPECT_EQ(0u, host.registry().size());
    const ModuleShutdownReport shutdown = host.shutdownAll();
    EXPECT_TRUE(shutdown.success);
    EXPECT_TRUE(shutdown.nothingToDo);
}

// ---------------------------------------------------------------------------
// Shutdown
// ---------------------------------------------------------------------------

TEST(module_host_shutdown_runs_in_reverse_dependency_order) {
    std::vector<std::string> events;
    FakeModule a, b, c;
    a.events = &events; a.name = "a";
    b.events = &events; b.name = "b";
    c.events = &events; c.name = "c";

    ModuleHost host;
    host.registerModule(makeDescriptor("a", {}, &a));
    host.registerModule(makeDescriptor("b", {"a"}, &b));
    host.registerModule(makeDescriptor("c", {"b"}, &c));
    host.initializeAll();

    const ModuleShutdownReport report = host.shutdownAll();
    EXPECT_TRUE(report.success);
    EXPECT_STREQ("c, b, a", join(report.shutdownOrder, ", "));
    EXPECT_STREQ("initialize:a, initialize:b, initialize:c, shutdown:c, shutdown:b, shutdown:a",
                 join(events, ", "));
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("a"));
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("b"));
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("c"));
    EXPECT_FALSE(host.fullyInitialized());
}

TEST(module_host_repeated_shutdown_is_idempotent) {
    std::vector<std::string> events;
    FakeModule a;
    a.events = &events; a.name = "a";

    ModuleHost host;
    host.registerModule(makeDescriptor("a", {}, &a));
    host.initializeAll();

    const ModuleShutdownReport first = host.shutdownAll();
    const ModuleShutdownReport second = host.shutdownAll();
    EXPECT_TRUE(first.success);
    EXPECT_TRUE(second.success);
    EXPECT_STREQ("a", join(first.shutdownOrder, ", "));
    EXPECT_TRUE(second.nothingToDo);
    EXPECT_EQ(1, a.shutdownCalls);
}

TEST(module_host_shutdown_after_failed_init_is_a_no-op) {
    std::vector<std::string> events;
    FakeModule base, bad;
    base.events = &events; base.name = "base";
    bad.events = &events; bad.name = "bad"; bad.initFailuresLeft = 1;

    ModuleHost host;
    host.registerModule(makeDescriptor("base", {}, &base));
    host.registerModule(makeDescriptor("bad", {"base"}, &bad));

    const ModuleInitReport init = host.initializeAll();
    EXPECT_FALSE(init.success);
    const ModuleShutdownReport shutdown = host.shutdownAll();
    EXPECT_TRUE(shutdown.success);
    EXPECT_TRUE(shutdown.nothingToDo);  // rollback already tore everything down
    EXPECT_EQ(1, base.shutdownCalls);
    EXPECT_EQ(0, bad.shutdownCalls);
}

TEST(module_host_dependency_is_never_destroyed_while_dependent_is_ready) {
    std::vector<std::string> events;
    FakeModule base, dependent;
    base.events = &events; base.name = "base";
    dependent.events = &events; dependent.name = "dependent";

    ModuleHost host;
    host.registerModule(makeDescriptor("base", {}, &base));
    host.registerModule(makeDescriptor("dependent", {"base"}, &dependent));
    host.initializeAll();

    // Destroying the dependency while the dependent is active must be refused.
    const Status refused = host.shutdownModule("base");
    EXPECT_FALSE(refused.ok);
    EXPECT_TRUE(refused.error.find("dependent") != std::string::npos);
    EXPECT_EQ(ModuleState::Ready, host.moduleState("base"));
    // Tear down in dependency order: dependent first, then base.
    EXPECT_TRUE(host.shutdownModule("dependent"));
    EXPECT_TRUE(host.shutdownModule("base"));
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("base"));
}

TEST(module_host_shutdown_module_of_unknown_or_uninitialized_module_fails) {
    std::vector<std::string> events;
    FakeModule registered;
    registered.events = &events; registered.name = "registered";

    ModuleHost host;
    host.registerModule(makeDescriptor("registered", {}, &registered));

    EXPECT_FALSE(host.shutdownModule("ghost").ok);
    const Status notInitialized = host.shutdownModule("registered");
    EXPECT_FALSE(notInitialized.ok);
    EXPECT_TRUE(notInitialized.error.find("not initialized") != std::string::npos);
    // Idempotent once shut down.
    host.initializeAll();
    EXPECT_TRUE(host.shutdownModule("registered"));
    EXPECT_TRUE(host.shutdownModule("registered"));
}

TEST(module_host_shutdown_exception_keeps_module_ready_for_retry) {
    std::vector<std::string> events;
    FakeModule a;
    a.events = &events; a.name = "a"; a.shutdownThrowsLeft = 1;

    ModuleHost host;
    host.registerModule(makeDescriptor("a", {}, &a));
    host.initializeAll();

    const ModuleShutdownReport first = host.shutdownAll();
    EXPECT_FALSE(first.success);
    EXPECT_EQ(static_cast<size_t>(1), first.cleanupFailures.size());
    EXPECT_STREQ("a", first.cleanupFailures.front().module);
    // The failing module stays Ready so the next call retries it.
    EXPECT_EQ(ModuleState::Ready, host.moduleState("a"));

    const ModuleShutdownReport second = host.shutdownAll();
    EXPECT_TRUE(second.success);
    EXPECT_STREQ("a", join(second.shutdownOrder, ", "));
    EXPECT_EQ(2, a.shutdownCalls);
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("a"));
}

TEST(module_host_teardown_continues_past_a_cleanup_failure) {
    std::vector<std::string> events;
    FakeModule a, b, c;
    a.events = &events; a.name = "a";
    b.events = &events; b.name = "b"; b.shutdownThrowsLeft = 1;
    c.events = &events; c.name = "c";

    ModuleHost host;
    host.registerModule(makeDescriptor("a", {}, &a));
    host.registerModule(makeDescriptor("b", {"a"}, &b));
    host.registerModule(makeDescriptor("c", {"b"}, &c));
    host.initializeAll();

    const ModuleShutdownReport report = host.shutdownAll();
    EXPECT_FALSE(report.success);
    // c and a are torn down despite b's failure; b stays Ready and is retried.
    EXPECT_STREQ("c, a", join(report.shutdownOrder, ", "));
    EXPECT_EQ(1, c.shutdownCalls);
    EXPECT_EQ(1, a.shutdownCalls);
    EXPECT_EQ(ModuleState::Ready, host.moduleState("b"));
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("c"));
    EXPECT_EQ(ModuleState::Shutdown, host.moduleState("a"));
}

// ---------------------------------------------------------------------------
// Integration with the lifecycle contract (docs/MODULE_REGISTRY.md section 8)
// ---------------------------------------------------------------------------

TEST(module_host_fake_lifecycle_full_cycle_succeeds) {
    // Mirrors the contract a lifecycle manager implements: register at startup,
    // initializeAll() during engine init, shutdownAll() during engine shutdown.
    std::vector<std::string> events;
    FakeModule core, memory, renderer;
    core.events = &events; core.name = "core";
    memory.events = &events; memory.name = "memory";
    renderer.events = &events; renderer.name = "renderer";

    ModuleHost host;
    host.registerModule(makeDescriptor("core", {}, &core));
    host.registerModule(makeDescriptor("memory", {"core"}, &memory));
    host.registerModule(makeDescriptor("renderer", {"memory"}, &renderer));

    const ModuleInitReport init = host.initializeAll();
    EXPECT_TRUE(init.success);
    EXPECT_STREQ("core, memory, renderer", join(init.dependencyOrder, ", "));
    // Lifecycle proceeds to "running", then shuts down.
    const ModuleShutdownReport shutdown = host.shutdownAll();
    EXPECT_TRUE(shutdown.success);
    EXPECT_STREQ("renderer, memory, core", join(shutdown.shutdownOrder, ", "));
}

TEST(module_host_fake_lifecycle_failure_aborts_and_cleans_up) {
    // Mirrors: initializeAll() fails -> lifecycle aborts startup -> shutdownAll() is
    // still called and must be a safe no-op (rollback already ran).
    std::vector<std::string> events;
    FakeModule core, memory, renderer;
    core.events = &events; core.name = "core";
    memory.events = &events; memory.name = "memory"; memory.initFailuresLeft = 1; memory.failureMessage = "out of memory";
    renderer.events = &events; renderer.name = "renderer";

    ModuleHost host;
    host.registerModule(makeDescriptor("core", {}, &core));
    host.registerModule(makeDescriptor("memory", {"core"}, &memory));
    host.registerModule(makeDescriptor("renderer", {"memory"}, &renderer));

    const ModuleInitReport init = host.initializeAll();
    EXPECT_FALSE(init.success);
    EXPECT_STREQ("memory", init.failures.front().module);
    EXPECT_TRUE(init.failures.front().message.find("out of memory") != std::string::npos);
    EXPECT_STREQ("renderer", join(init.skipped, ", "));
    EXPECT_STREQ("memory", init.failures.front().module);

    // The lifecycle calls shutdownAll() unconditionally; it must not double-tear down.
    const ModuleShutdownReport shutdown = host.shutdownAll();
    EXPECT_TRUE(shutdown.success);
    EXPECT_TRUE(shutdown.nothingToDo);
    EXPECT_EQ(1, core.shutdownCalls);  // rolled back during initializeAll(), not again
    EXPECT_EQ(0, renderer.shutdownCalls);
    EXPECT_EQ(0, memory.shutdownCalls);
    EXPECT_STREQ("initialize:core, initialize:memory, shutdown:core", join(events, ", "));
}

TEST(module_host_init_report_summary_is_descriptive) {
    std::vector<std::string> events;
    FakeModule bad;
    bad.events = &events; bad.name = "bad"; bad.initFailuresLeft = 1; bad.failureMessage = "boom";

    ModuleHost host;
    host.registerModule(makeDescriptor("bad", {}, &bad));

    ModuleInitReport report = host.initializeAll();
    EXPECT_STREQ(report.summary().find("bad") != std::string::npos && report.summary().find("boom") != std::string::npos
                     ? report.summary()
                     : "missing diagnostics",
                 report.summary());

    host.shutdownAll();
    EXPECT_STREQ("module shutdown already complete (nothing to do)", host.shutdownAll().summary());
}
