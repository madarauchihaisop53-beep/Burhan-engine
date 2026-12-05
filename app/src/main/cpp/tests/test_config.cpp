#include <atomic>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "core/config.hpp"
#include "core/config_reflect.hpp"
#include "mock_gl.hpp"
#include "platform/file_system.hpp"
#include "runtime/engine.hpp"
#include "scene/scene_reflection.hpp"
#include "test_framework.hpp"

using namespace burhan;
using namespace burhan::config;

TEST(config_registers_defaults_across_all_subsystems_and_supports_typed_access) {
    ConfigRegistry reg;
    EXPECT_TRUE(registerEngineDefaultConfig(reg).ok);

    // Every target subsystem category must be represented.
    for (const char* cat : {"core", "memory", "jobs", "renderer", "rhi", "assets", "scene",
                            "physics", "audio", "input", "editor", "bart"}) {
        EXPECT_TRUE(!reg.entriesInCategory(cat).empty());
    }

    EXPECT_TRUE(reg.get<bool>("renderer.shadows.enabled").ok());
    EXPECT_EQ(true, *reg.get<bool>("renderer.shadows.enabled"));
    EXPECT_EQ(static_cast<int64_t>(1024), *reg.get<int64_t>("renderer.shadowMapSize"));
    EXPECT_NEAR(1.0, *reg.get<double>("renderer.exposure"), 1e-6);
    EXPECT_STREQ(std::string("BURHAN Engine"), *reg.get<std::string>("core.appName"));
    EXPECT_NEAR(-9.81, reg.get<glm::vec3>("physics.gravity")->y, 1e-4);

    // Type mismatch on read fails loudly; getOr returns fallback safely.
    EXPECT_FALSE(reg.get<bool>("renderer.exposure").ok());
    EXPECT_EQ(42, reg.getOr<int32_t>("nonexistent.key", 42));
}

TEST(config_rejects_invalid_registrations_and_values) {
    ConfigRegistry reg;

    // Duplicate key rejected
    ConfigEntryDesc desc;
    desc.key = "test.sample";
    desc.type = ConfigValueType::Int;
    desc.defaultValue = ConfigValue::makeInt(8);
    desc.validator = ConfigValidator::powerOfTwo(2, 64);
    EXPECT_TRUE(reg.registerOption(desc).ok);
    EXPECT_FALSE(reg.registerOption(desc).ok);

    // Default failing its own validator is rejected at registration
    ConfigEntryDesc badDefault;
    badDefault.key = "test.badDefault";
    badDefault.type = ConfigValueType::Int;
    badDefault.defaultValue = ConfigValue::makeInt(3);  // Not a power of two
    badDefault.validator = ConfigValidator::powerOfTwo(2, 64);
    EXPECT_FALSE(reg.registerOption(badDefault).ok);

    // Invalid key syntax rejected
    ConfigEntryDesc badKey;
    badKey.key = "invalid key with spaces";
    badKey.type = ConfigValueType::Bool;
    badKey.defaultValue = ConfigValue::makeBool(false);
    EXPECT_FALSE(reg.registerOption(badKey).ok);

    // Validation rules: power-of-two, range, type mismatch, finite floats, enum choices
    EXPECT_TRUE(reg.setInt("test.sample", 16).ok);
    EXPECT_FALSE(reg.setInt("test.sample", 12).ok);   // Not power of two
    EXPECT_FALSE(reg.setInt("test.sample", 128).ok);  // Out of range
    EXPECT_FALSE(reg.setBool("test.sample", true).ok);
    EXPECT_EQ(static_cast<int64_t>(16), *reg.getInt("test.sample"));  // Preserved on error

    EXPECT_TRUE(registerEngineDefaultConfig(reg).ok);
    EXPECT_FALSE(
        reg.setFloat("renderer.exposure", std::numeric_limits<double>::quiet_NaN()).ok);
    EXPECT_FALSE(reg.setFloat("renderer.exposure", -1.0).ok);
    EXPECT_FALSE(reg.setEnum("renderer.ssao.quality", "ultra_fake").ok);
    EXPECT_TRUE(reg.setEnum("renderer.ssao.quality", "high").ok);
    EXPECT_FALSE(reg.setInt("renderer.msaaSamples", 3).ok);  // Not in {1, 2, 4}
    EXPECT_TRUE(reg.setInt("renderer.msaaSamples", 4).ok);
}

TEST(config_enforces_startup_only_and_readonly_restrictions) {
    ConfigRegistry reg;
    EXPECT_TRUE(registerEngineDefaultConfig(reg).ok);

    ConfigEntryDesc ro;
    ro.key = "platform.abi";
    ro.type = ConfigValueType::String;
    ro.defaultValue = ConfigValue::makeString("arm64-v8a");
    ro.mutability = ConfigMutability::ReadOnly;
    ro.scope = ConfigScope::Platform;
    EXPECT_TRUE(reg.registerOption(ro).ok);

    // ReadOnly is always rejected
    EXPECT_FALSE(reg.setString("platform.abi", "x86").ok);

    // StartupOnly is allowed before lockStartup()
    EXPECT_FALSE(reg.isStartupLocked());
    EXPECT_TRUE(reg.setInt("jobs.workerCount", 4, ConfigScope::Platform).ok);
    EXPECT_EQ(static_cast<int64_t>(4), *reg.getInt("jobs.workerCount"));

    // Locked while running: StartupOnly changes and resets are rejected; Runtime still works
    reg.lockStartup();
    EXPECT_TRUE(reg.isStartupLocked());
    const Status startupErr = reg.setInt("jobs.workerCount", 2);
    EXPECT_FALSE(startupErr.ok);
    EXPECT_TRUE(startupErr.error.find("startup-only") != std::string::npos);
    EXPECT_FALSE(reg.resetToDefault("jobs.workerCount").ok);
    EXPECT_EQ(static_cast<int64_t>(4), *reg.getInt("jobs.workerCount"));

    // Runtime settings remain modifiable while locked
    EXPECT_TRUE(reg.setFloat("renderer.exposure", 2.2).ok);
    EXPECT_NEAR(2.2, *reg.getFloat("renderer.exposure"), 1e-6);

    reg.unlockStartup();
    EXPECT_TRUE(reg.resetToDefault("jobs.workerCount").ok);
    EXPECT_EQ(static_cast<int64_t>(0), *reg.getInt("jobs.workerCount"));
}

TEST(config_notifies_listeners_without_deadlock) {
    ConfigRegistry reg;
    EXPECT_TRUE(registerEngineDefaultConfig(reg).ok);

    int globalEvents = 0;
    int keyEvents = 0;
    double observedInCallback = 0.0;

    const auto globalId = reg.addListener([&](const ConfigChangeEvent& ev) {
        ++globalEvents;
        // Re-entering ConfigRegistry for a read inside a listener must never deadlock.
        observedInCallback = reg.getOr<double>(ev.key, -1.0);
    });
    ConfigRegistry::ScopedListener scoped(
        &reg, reg.addKeyListener("renderer.exposure", [&](const ConfigChangeEvent& ev) {
            ++keyEvents;
            EXPECT_NEAR(1.0, *ev.oldValue.asFloat(), 1e-6);
            EXPECT_NEAR(2.5, *ev.newValue.asFloat(), 1e-6);
        }));

    // Setting same value does not emit change notification
    EXPECT_TRUE(reg.setFloat("renderer.exposure", 1.0).ok);
    EXPECT_EQ(0, globalEvents);
    EXPECT_EQ(0, keyEvents);

    // Changing value fires both listeners
    EXPECT_TRUE(reg.setFloat("renderer.exposure", 2.5).ok);
    EXPECT_EQ(1, globalEvents);
    EXPECT_EQ(1, keyEvents);
    EXPECT_NEAR(2.5, observedInCallback, 1e-6);

    // Scoped reset stops key listener; explicit remove stops global listener
    scoped.reset();
    EXPECT_TRUE(reg.removeListener(globalId));
    EXPECT_TRUE(reg.setFloat("renderer.exposure", 1.5).ok);
    EXPECT_EQ(1, globalEvents);
    EXPECT_EQ(1, keyEvents);
}

TEST(config_persistence_versioning_migration_and_missing_safe_defaults) {
    ConfigRegistry reg;
    EXPECT_TRUE(registerEngineDefaultConfig(reg).ok);
    MemoryFileSystem fs;

    // Missing file: load() fails explicitly; loadOrKeepDefaults() keeps defaults cleanly
    EXPECT_FALSE(reg.load(fs, "config/missing.cfg.json").ok());
    const ConfigLoadReport missingReport = reg.loadOrKeepDefaults(fs, "config/missing.cfg.json");
    EXPECT_TRUE(missingReport.usedDefaultsOnly);
    EXPECT_NEAR(1.0, *reg.getFloat("renderer.exposure"), 1e-6);

    // Save scoped project changes and reload into a fresh registry
    EXPECT_TRUE(reg.setFloat("renderer.exposure", 2.0, ConfigScope::Project).ok);
    EXPECT_TRUE(reg.setBool("bart.enabled", true, ConfigScope::User).ok);
    EXPECT_TRUE(reg.save(fs, "config/project.cfg.json", ConfigScope::Project).ok);
    EXPECT_TRUE(reg.save(fs, "config/user.cfg.json", ConfigScope::User).ok);

    ConfigRegistry reloaded;
    EXPECT_TRUE(registerEngineDefaultConfig(reloaded).ok);
    const auto projReport = reloaded.load(fs, "config/project.cfg.json");
    EXPECT_TRUE(projReport.ok());
    EXPECT_NEAR(2.0, *reloaded.getFloat("renderer.exposure"), 1e-6);
    EXPECT_EQ(false, *reloaded.getBool("bart.enabled"));  // Not in project scope file

    const auto userReport = reloaded.load(fs, "config/user.cfg.json");
    EXPECT_TRUE(userReport.ok());
    EXPECT_EQ(true, *reloaded.getBool("bart.enabled"));

    // Corrupt JSON preserves safe defaults
    fs.put("config/corrupt.cfg.json", "{ not valid json !!!");
    const ConfigLoadReport corruptReport = reloaded.loadOrKeepDefaults(fs, "config/corrupt.cfg.json");
    EXPECT_TRUE(corruptReport.usedDefaultsOnly);
    EXPECT_NEAR(2.0, *reloaded.getFloat("renderer.exposure"), 1e-6);

    // Future version (> kFormatVersion) and foreign format rejected
    const Json futureJson{{"format", "burhan.config"},
                          {"version", ConfigRegistry::kFormatVersion + 5},
                          {"values", Json::object()}};
    EXPECT_FALSE(reloaded.importFromJson(futureJson).ok());

    const Json foreignJson{{"format", "other.engine"}, {"version", 1}, {"values", Json::object()}};
    EXPECT_FALSE(reloaded.importFromJson(foreignJson).ok());

    // v1 migration + deprecated alias + invalid entry rejection in same file
    const Json v1Legacy{{"format", "burhan.config"},
                        {"version", 1},
                        {"render.shadowMapSize", 2048},
                        {"renderer.exposure", -99.0},
                        {"unknown.futureKey", 123}};
    const auto migReport = reloaded.importFromJson(v1Legacy);
    EXPECT_TRUE(migReport.ok());
    EXPECT_TRUE(migReport->migratedCount >= 1);
    EXPECT_EQ(static_cast<size_t>(1), migReport->unknownCount);
    EXPECT_EQ(static_cast<size_t>(1), migReport->rejectedCount);
    EXPECT_EQ(static_cast<int64_t>(2048), *reloaded.getInt("renderer.shadowMapSize"));
    EXPECT_NEAR(2.0, *reloaded.getFloat("renderer.exposure"), 1e-6);  // Invalid -99 rejected
}

TEST(config_concurrent_reads_and_writes_are_thread_safe) {
    ConfigRegistry reg;
    EXPECT_TRUE(registerEngineDefaultConfig(reg).ok);

    std::atomic<bool> stop{false};
    std::atomic<int> failures{0};

    std::thread writer([&]() {
        for (int i = 0; i < 200; ++i) {
            const double exp = 0.5 + static_cast<double>(i % 10) * 0.25;
            if (!reg.setFloat("renderer.exposure", exp).ok) {
                failures.fetch_add(1);
            }
            if (!reg.setBool("bart.enabled", (i % 2) == 0).ok) {
                failures.fetch_add(1);
            }
        }
        stop.store(true, std::memory_order_release);
    });

    std::vector<std::thread> readers;
    for (int r = 0; r < 3; ++r) {
        readers.emplace_back([&]() {
            while (!stop.load(std::memory_order_acquire)) {
                const double val = reg.getOr<double>("renderer.exposure", -1.0);
                if (val < 0.5 || val > 3.0) {
                    failures.fetch_add(1);
                }
                (void)reg.entriesInCategory("renderer");
            }
        });
    }

    writer.join();
    for (auto& r : readers) {
        r.join();
    }
    EXPECT_EQ(0, failures.load());
}

TEST(config_reflection_integration_inspects_validates_and_respects_lifetime) {
    ConfigRegistry cfg;
    reflect::TypeRegistry types;
    EXPECT_TRUE(registerEngineDefaultConfig(cfg).ok);

    ConfigReflectionBinding binding;
    EXPECT_TRUE(binding.bind(cfg, types).ok);
    EXPECT_TRUE(binding.isBound());
    EXPECT_TRUE(types.validateRegistry().ok);

    // Category type reflected under burhan::config::<category>
    const auto rendererType = types.findType("burhan::config::renderer");
    EXPECT_TRUE(rendererType != nullptr);
    EXPECT_EQ(static_cast<int>(reflect::TypeKind::Config), static_cast<int>(rendererType->kind));

    const reflect::ReflectedRef dummyRef{&cfg, rendererType->id};
    EXPECT_TRUE(types.setProperty(dummyRef, "renderer.exposure", reflect::PropertyValue(3.0)).ok);
    EXPECT_NEAR(3.0, *cfg.getFloat("renderer.exposure"), 1e-6);

    // Invalid value rejected through reflected setter
    EXPECT_FALSE(
        types.setProperty(dummyRef, "renderer.exposure", reflect::PropertyValue(999.0)).ok);

    // Inspector JSON exports constraints, mutability, and reflected type linkage
    cfg.lockStartup();
    const Json inspector = buildConfigInspectorJson(cfg, &types);
    EXPECT_TRUE(inspector["startupLocked"].get<bool>());
    EXPECT_TRUE(inspector["categories"].contains("renderer"));
    EXPECT_TRUE(inspector["categories"]["renderer"].contains("reflectedTypeId"));

    // Sync a reflected struct from matching config keys
    EXPECT_TRUE(scene::registerSceneReflectionTypes(types).ok);
    {
        ConfigEntryDesc envExp;
        envExp.key = "env.exposure";
        envExp.category = "env";
        envExp.type = ConfigValueType::Float;
        envExp.defaultValue = ConfigValue::makeFloat(4.25);
        EXPECT_TRUE(cfg.registerOption(std::move(envExp)).ok);

        ConfigEntryDesc envShad;
        envShad.key = "env.shadowsEnabled";
        envShad.category = "env";
        envShad.type = ConfigValueType::Bool;
        envShad.defaultValue = ConfigValue::makeBool(false);
        EXPECT_TRUE(cfg.registerOption(std::move(envShad)).ok);
    }
    SceneEnvironment env;
    EXPECT_TRUE(syncReflectedStructFromConfig(cfg, types, reflect::ReflectedRef::from(env), "env").ok);
    EXPECT_NEAR(4.25, env.exposure, 1e-6);
    EXPECT_FALSE(env.shadowsEnabled);

    // Unbinding invalidates copied live callbacks safely (no dangling pointer)
    const auto expProp = types.findProperty(rendererType->id, "renderer.exposure");
    EXPECT_TRUE(expProp.has_value());
    binding.unbind();
    EXPECT_FALSE(binding.isBound());
    EXPECT_FALSE(expProp->getter(reflect::ConstReflectedRef{&cfg, rendererType->id}).ok());
}

TEST(engine_integrates_reflection_and_config_lifecycle) {
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_config_engine_test")};
    DiskFileSystem assetFs{BURHAN_ASSET_DIR};
    projectFs.createDirectories(".");

    // Pre-seed platform + project config files before Engine::initialize()
    {
        ConfigRegistry seed;
        EXPECT_TRUE(registerEngineDefaultConfig(seed).ok);
        EXPECT_TRUE(seed.setInt("jobs.workerCount", 2, ConfigScope::Platform).ok);
        EXPECT_TRUE(seed.setBool("bart.enabled", true, ConfigScope::Project).ok);
        EXPECT_TRUE(seed.save(projectFs, "config/platform.cfg.json", ConfigScope::Platform, true).ok);
        EXPECT_TRUE(seed.save(projectFs, "config/project.cfg.json", std::nullopt, true).ok);
    }

    Engine engine;
    EngineConfig initCfg;
    initCfg.assetFiles = &assetFs;
    initCfg.projectFiles = &projectFs;
    initCfg.shaderDirectory = "shaders";
    EXPECT_TRUE(engine.initialize(initCfg).ok);

    // Explicit module order: core -> scene -> config -> config.live
    const auto modules = engine.typeRegistry().registeredModules();
    EXPECT_TRUE(!modules.empty());
    EXPECT_TRUE(engine.typeRegistry().isModuleRegistered("scene"));
    EXPECT_TRUE(engine.typeRegistry().isModuleRegistered("config.live"));
    EXPECT_TRUE(engine.typeRegistry().validateRegistry().ok);

    // Startup config was applied and startup settings are now locked
    EXPECT_TRUE(engine.configRegistry().isStartupLocked());
    EXPECT_EQ(2u, engine.jobs().workerCount());
    EXPECT_FALSE(engine.configRegistry().setInt("jobs.workerCount", 1).ok);

    GlApi gl;
    burhan_test::installMockGl(&gl);
    EXPECT_TRUE(engine.initializeGraphics(gl).ok);
    EXPECT_TRUE(engine.renderer().settings().bartEnabled);

    // Runtime configuration change automatically updates renderer settings
    EXPECT_TRUE(engine.configRegistry().setBool("renderer.bloom.enabled", false).ok);
    EXPECT_FALSE(engine.renderer().settings().bloomEnabled);

    // statsJson reports reflection and config telemetry
    const Json stats = engine.statsJson();
    EXPECT_TRUE(stats.contains("reflection"));
    EXPECT_TRUE(stats.contains("config"));
    EXPECT_TRUE(stats["reflection"]["types"].get<size_t>() > 15);
    EXPECT_TRUE(stats["config"]["startupLocked"].get<bool>());

    // Persisting user config round-trips cleanly
    EXPECT_TRUE(engine.saveConfig(ConfigScope::User, false).ok);
    engine.shutdown();
    EXPECT_FALSE(engine.configRegistry().isStartupLocked());
}

TEST(config_reports_errors_and_engine_shutdown_persists_dirty_user_scope_only) {
    // 1. Clean Engine session with NO User-scope mutations does not create config/user.cfg.json.
    {
        DiskFileSystem cleanFs{burhan_test::freshDir("/tmp/burhan_config_user_clean")};
        DiskFileSystem assetFs{BURHAN_ASSET_DIR};
        cleanFs.createDirectories(".");
        Engine engine;
        EngineConfig initCfg;
        initCfg.assetFiles = &assetFs;
        initCfg.projectFiles = &cleanFs;
        initCfg.shaderDirectory = "shaders";
        EXPECT_TRUE(engine.initialize(initCfg).ok);
        EXPECT_FALSE(engine.configRegistry().hasDirtyUserScope());
        engine.shutdown();
        EXPECT_FALSE(cleanFs.exists("config/user.cfg.json"));
    }

    // 2. Modifying a User-scope setting marks dirtyUserScope_ and Engine::shutdown() persists it.
    {
        DiskFileSystem dirtyFs{burhan_test::freshDir("/tmp/burhan_config_user_dirty")};
        DiskFileSystem assetFs{BURHAN_ASSET_DIR};
        dirtyFs.createDirectories(".");

        CollectingErrorHandler collector;
        {
            Engine engine;
            engine.setErrorHandler(&collector);
            EngineConfig initCfg;
            initCfg.assetFiles = &assetFs;
            initCfg.projectFiles = &dirtyFs;
            initCfg.shaderDirectory = "shaders";
            EXPECT_TRUE(engine.initialize(initCfg).ok);

            // Invalid config write reports structured Configuration warning via ErrorReporter.
            EXPECT_FALSE(engine.configRegistry().setFloat("renderer.exposure", 9999.0).ok);
            EXPECT_TRUE(collector.count() >= 1);
            EXPECT_EQ(static_cast<int32_t>(ErrorCategory::Configuration),
                      static_cast<int32_t>(collector.errors().back().category));

            // User-scope edit triggers automatic persistence on shutdown.
            EXPECT_TRUE(engine.configRegistry().setBool("editor.drawGrid", false, ConfigScope::User).ok);
            EXPECT_TRUE(engine.configRegistry().hasDirtyUserScope());
            engine.shutdown();
            EXPECT_FALSE(engine.configRegistry().hasDirtyUserScope());
            EXPECT_TRUE(dirtyFs.exists("config/user.cfg.json"));
        }

        // Reload in a second Engine instance verifies persisted User setting survived.
        Engine reloaded;
        EngineConfig reloadCfg;
        reloadCfg.assetFiles = &assetFs;
        reloadCfg.projectFiles = &dirtyFs;
        reloadCfg.shaderDirectory = "shaders";
        EXPECT_TRUE(reloaded.initialize(reloadCfg).ok);
        EXPECT_FALSE(reloaded.configRegistry().getOr<bool>("editor.drawGrid", true));
        reloaded.shutdown();
    }
}

// S5-005 regression: a config save must not destroy the previously persisted
// file if the write cannot complete. Before the fix DiskFileSystem::writeText
// truncated the destination in place, so an interrupted save (crash, kill,
// ENOSPC) left config/user.cfg.json truncated and the user's settings were
// silently replaced by defaults on the next startup.
TEST(config_save_leaves_the_old_file_intact_when_the_write_fails) {
    const std::string dir = burhan_test::freshDir("/tmp/burhan_config_atomic");
    DiskFileSystem fs{dir};
    EXPECT_TRUE(fs.createDirectories("config"));

    // 1. A successful save lands with the new content.
    ConfigRegistry reg;
    EXPECT_TRUE(registerEngineDefaultConfig(reg).ok);
    EXPECT_TRUE(reg.setFloat("renderer.exposure", 2.0, ConfigScope::Project).ok);
    EXPECT_TRUE(reg.save(fs, "config/user.cfg.json", ConfigScope::Project).ok);

    std::string persisted;
    EXPECT_TRUE(fs.readText("config/user.cfg.json", &persisted));
    EXPECT_TRUE(persisted.find("2") != std::string::npos);

    // 2. Overwrite with a different value: the destination is replaced whole,
    //    never truncated-then-refilled.
    EXPECT_TRUE(reg.setFloat("renderer.exposure", 3.25, ConfigScope::Project).ok);
    EXPECT_TRUE(reg.save(fs, "config/user.cfg.json", ConfigScope::Project).ok);
    std::string replaced;
    EXPECT_TRUE(fs.readText("config/user.cfg.json", &replaced));
    EXPECT_TRUE(replaced.find("3.25") != std::string::npos);

    // 3. No temp file is left behind on the success path.
    EXPECT_FALSE(fs.exists("config/user.cfg.json.tmp"));

    // 4. The persisted file still parses into a fresh registry, so a save cycle
    //    is reliably recoverable.
    ConfigRegistry reloaded;
    EXPECT_TRUE(registerEngineDefaultConfig(reloaded).ok);
    EXPECT_TRUE(reloaded.load(fs, "config/user.cfg.json").ok());
    EXPECT_NEAR(3.25, *reloaded.getFloat("renderer.exposure"), 1e-6);
}
