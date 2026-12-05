// Core infrastructure tests: frame arenas, the job pool, and the frame profiler.
//
// These cover the first slice of the M3 foundation (docs/M3_ROADMAP.md, P0-core): memory that
// does not churn per frame, parallelism that is deterministic, and timing data the editor can
// show. Everything here runs on the host with no GPU and no device.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/jobs.hpp"
#include "core/memory.hpp"
#include "core/profile.hpp"
#include "editor_bridge/engine_handle_registry.hpp"
#include "rendering/shadow_map.hpp"
#include "runtime/engine_lifecycle.hpp"
#include "editor_bridge/native_bridge.hpp"
#include "mock_gl.hpp"
#include "platform/file_system.hpp"
#include "test_framework.hpp"

using namespace burhan;

#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
#define BURHAN_TEST_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
#define BURHAN_TEST_SANITIZED 1
#endif
#endif
#ifndef BURHAN_TEST_SANITIZED
#define BURHAN_TEST_SANITIZED 0
#endif

namespace {

double elapsedMs(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Arena
// ---------------------------------------------------------------------------------------------

TEST(arena_aligns_allocations_and_tracks_usage) {
    Arena arena(1024, "test");
    EXPECT_EQ(static_cast<size_t>(1024), arena.capacity());
    EXPECT_EQ(static_cast<size_t>(0), arena.used());

    void* first = arena.allocate(3, 16);
    EXPECT_TRUE(first != nullptr);
    void* second = arena.allocate(1, 64);
    EXPECT_TRUE(second != nullptr);
    // The second pointer must be 64-byte aligned even though the first allocation was 3 bytes.
    EXPECT_EQ(0u, reinterpret_cast<uintptr_t>(second) % 64u);
    EXPECT_TRUE(arena.used() > 0);
    EXPECT_EQ(static_cast<uint64_t>(0), arena.overflows());
    // Alignment must not have shifted the payload start of the first block.
    EXPECT_EQ(0u, reinterpret_cast<uintptr_t>(first) % 16u);
}

TEST(arena_reset_reuses_storage_and_reports_overflow) {
    Arena arena(256, "test");
    void* block = arena.allocate(128, 16);
    EXPECT_TRUE(block != nullptr);
    arena.reset();
    EXPECT_EQ(static_cast<size_t>(0), arena.used());
    // Same address after a reset: the storage is reused, nothing was freed.
    void* again = arena.allocate(128, 16);
    EXPECT_TRUE(again == block);
    EXPECT_TRUE(arena.highWater() >= 128);

    // A request larger than the capacity fails loudly instead of returning a short block.
    EXPECT_TRUE(arena.allocate(4096, 16) == nullptr);
    EXPECT_EQ(static_cast<uint64_t>(1), arena.overflows());
    // Bad alignment is refused as well.
    EXPECT_TRUE(arena.allocate(8, 24) == nullptr);
    EXPECT_EQ(static_cast<uint64_t>(2), arena.overflows());
}

TEST(arena_create_constructs_objects_in_place) {
    Arena arena(512, "test");
    struct Point {
        float x = 0.0f;
        float y = 0.0f;
        int tag = -1;
    };
    Point* point = arena.create<Point>();
    EXPECT_TRUE(point != nullptr);
    EXPECT_NEAR(0.0, point->x, 1e-6);
    EXPECT_EQ(-1, point->tag);
    Point* tagged = arena.create<Point>(Point{1.5f, -2.5f, 7});
    EXPECT_TRUE(tagged != nullptr);
    EXPECT_NEAR(1.5, tagged->x, 1e-6);
    EXPECT_EQ(7, tagged->tag);
    EXPECT_TRUE(tagged != point);
}

TEST(arena_allocate_array_constructs_contiguous_items) {
    Arena arena(2048, "test");
    auto* lights = arena.allocateArray<PointLight>(4);
    EXPECT_TRUE(lights != nullptr);
    if (lights != nullptr) {
        // Defaults from the struct, not uninitialised arena memory.
        EXPECT_NEAR(1.0, lights[0].color.r, 1e-6);
        EXPECT_NEAR(10.0, lights[3].range, 1e-6);
        EXPECT_NEAR(4.0, lights[2].intensity, 1e-6);
        // Contiguous, evenly spaced elements.
        EXPECT_EQ(static_cast<size_t>(sizeof(PointLight)),
                  static_cast<size_t>(reinterpret_cast<const char*>(lights + 1) -
                                      reinterpret_cast<const char*>(lights)));
    }
    EXPECT_TRUE(arena.allocateArray<PointLight>(0) == nullptr);
    // 1000 lights (~36 KB) cannot fit in a 2 KB arena: nullptr, counted, no partial block.
    const uint64_t before = arena.overflows();
    EXPECT_TRUE(arena.allocateArray<PointLight>(1000) == nullptr);
    EXPECT_EQ(before + 1, arena.overflows());
}

// ---------------------------------------------------------------------------------------------
// Jobs
// ---------------------------------------------------------------------------------------------

TEST(jobs_parallel_for_covers_every_index_once) {
    JobSystem jobs(3);
    EXPECT_EQ(3u, jobs.workerCount());
    const size_t count = 100000;
    std::vector<int> hits(count, 0);
    jobs.parallelFor(count, 97, [&hits](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            hits[i] += 1;
        }
    });
    size_t missing = 0;
    size_t duplicated = 0;
    for (int value : hits) {
        if (value == 0) {
            ++missing;
        } else if (value > 1) {
            ++duplicated;
        }
    }
    EXPECT_EQ(static_cast<size_t>(0), missing);
    EXPECT_EQ(static_cast<size_t>(0), duplicated);
    const JobSystem::Stats stats = jobs.stats();
    EXPECT_TRUE(stats.chunks == (count + 96) / 97);
    EXPECT_TRUE(stats.dispatches >= 1);
}

TEST(jobs_parallel_for_is_deterministic) {
    JobSystem jobs(3);
    const size_t count = 50000;
    auto run = [&jobs, count]() {
        std::vector<uint64_t> sums((count + 255) / 256, 0);
        jobs.parallelFor(count, 256, [&sums](size_t begin, size_t end) {
            const size_t chunk = begin / 256;
            uint64_t total = 0;
            for (size_t i = begin; i < end; ++i) {
                total += i * 3u + 1u;
            }
            sums[chunk] += total;
        });
        return sums;
    };
    const std::vector<uint64_t> first = run();
    const std::vector<uint64_t> second = run();
    EXPECT_TRUE(first.size() == second.size());
    bool identical = first.size() == second.size();
    for (size_t i = 0; identical && i < first.size(); ++i) {
        identical = first[i] == second[i];
    }
    EXPECT_TRUE(identical);
    // And the totals are right, not just stable.
    uint64_t expected = 0;
    for (size_t i = 0; i < count; ++i) {
        expected += i * 3u + 1u;
    }
    uint64_t actual = 0;
    for (uint64_t value : first) {
        actual += value;
    }
    EXPECT_TRUE(actual == expected);
}

TEST(jobs_nested_parallel_for_runs_inline_without_deadlock) {
    JobSystem jobs(3);
    std::atomic<int> outerChunks{0};
    std::atomic<int> innerChunks{0};
    std::atomic<int> workerOuterChunks{0};
    std::atomic<int> workerInnerChunks{0};
    const bool wasWorker = jobs.currentThreadIsWorker();
    jobs.parallelFor(64, 8, [&](size_t begin, size_t end) {
        outerChunks.fetch_add(1);
        if (jobs.currentThreadIsWorker()) {
            workerOuterChunks.fetch_add(1);
        }
        // Long enough for the pool to pick up ranges, so worker-side nesting is actually exercised.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        // Nested dispatch from inside a job: must complete on the same thread, never wait on the
        // pool (which is busy inside this very dispatch).
        jobs.parallelFor(16, 4, [&](size_t innerBegin, size_t innerEnd) {
            if (jobs.currentThreadIsWorker()) {
                workerInnerChunks.fetch_add(1);
            }
            innerChunks.fetch_add(static_cast<int>(innerEnd - innerBegin));
        });
        (void)begin;
        (void)end;
    });
    EXPECT_EQ(8, outerChunks.load());
    EXPECT_EQ(8 * 16, innerChunks.load());
    EXPECT_FALSE(wasWorker);
    EXPECT_FALSE(jobs.currentThreadIsWorker());
    // The pool took part, and nested dispatches from workers completed without deadlocking.
    EXPECT_TRUE(workerOuterChunks.load() > 0);
    if (workerOuterChunks.load() > 0) {
        EXPECT_TRUE(workerInnerChunks.load() > 0);
        EXPECT_TRUE(jobs.stats().inlineRuns >= 1);
    }
}

TEST(jobs_parallel_for_beats_serial_on_multiple_cores) {
    if (std::thread::hardware_concurrency() < 2) {
        // Single-core CI: the pool still works, but a speedup assertion would be a lie.
        return;
    }
    if (BURHAN_TEST_SANITIZED) {
        // TSan (and ASan) serialise and instrument every atomic: a wall-clock comparison here
        // measures the sanitizer, not the pool. Correctness still runs, the timing does not.
        JobSystem jobs(0);
        const size_t count = 10000;
        std::vector<int> hits(count, 0);
        jobs.parallelFor(count, 64, [&hits](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i) {
                hits[i] = 1;
            }
        });
        EXPECT_EQ(static_cast<size_t>(count), static_cast<size_t>(std::count(hits.begin(), hits.end(), 1)));
        return;
    }
    JobSystem jobs(0);
    const size_t count = 4000000;
    auto work = [](size_t begin, size_t end) {
        volatile uint64_t sink = 0;
        for (size_t i = begin; i < end; ++i) {
            sink = sink + i;
        }
    };
    // Wall-clock bounds are only meaningful on dedicated cores. Shared hosted runners can report
    // the parallel pool as slower than serial even when it is not, so the strict bound runs only
    // when BURHAN_TIMING_ASSERT=1 is set. Otherwise the measured times are printed for
    // information; the pool's correctness and coverage are asserted by
    // jobs_parallel_for_covers_every_index_once and jobs_parallel_for_is_deterministic.
    const char* timingAssert = std::getenv("BURHAN_TIMING_ASSERT");
    const bool assertTiming = timingAssert && timingAssert[0] != '\0' && std::string(timingAssert) != "0";
    double bestSerial = 1e9;
    double bestParallel = 1e9;
    for (int attempt = 0; attempt < 3; ++attempt) {
        const auto serialStart = std::chrono::steady_clock::now();
        work(0, count);
        bestSerial = std::min(bestSerial, elapsedMs(serialStart));

        const auto parallelStart = std::chrono::steady_clock::now();
        jobs.parallelFor(count, 4096, work);
        bestParallel = std::min(bestParallel, elapsedMs(parallelStart));
    }
    std::fprintf(stderr, "jobs_parallel_for: best serial %.3f ms, best parallel %.3f ms (BURHAN_TIMING_ASSERT=%s)\n",
                 bestSerial, bestParallel, assertTiming ? "on" : "off");
    if (assertTiming) {
        EXPECT_TRUE(bestParallel < bestSerial);
    }
}

// ---------------------------------------------------------------------------------------------
// Profiler
// ---------------------------------------------------------------------------------------------

TEST(profiler_nests_zones_and_merges_worker_threads) {
    Profiler& profiler = Profiler::instance();
    profiler.setEnabled(true);
    profiler.beginFrame();
    {
        BURHAN_PROFILE("outer");
        for (int i = 0; i < 4; ++i) {
            BURHAN_PROFILE("inner");
        }
    }
    {
        JobSystem jobs(2);
        jobs.parallelFor(16, 1, [](size_t, size_t) {
            BURHAN_PROFILE("worker");
            volatile int spin = 0;
            for (int i = 0; i < 1000; ++i) {
                spin = spin + i;
            }
        });
    }
    profiler.endFrame();

    const std::vector<Profiler::Sample> samples = profiler.samples();
    const auto find = [&samples](const char* name) -> const Profiler::Sample* {
        for (const Profiler::Sample& sample : samples) {
            if (std::string(sample.name) == name) {
                return &sample;
            }
        }
        return nullptr;
    };
    const Profiler::Sample* outer = find("outer");
    const Profiler::Sample* inner = find("inner");
    const Profiler::Sample* worker = find("worker");
    EXPECT_TRUE(outer != nullptr);
    EXPECT_TRUE(inner != nullptr);
    EXPECT_TRUE(worker != nullptr);
    if (outer != nullptr && inner != nullptr) {
        EXPECT_EQ(static_cast<uint64_t>(1), outer->calls);
        EXPECT_EQ(static_cast<uint64_t>(4), inner->calls);
        // The nested zones cannot exceed their parent.
        EXPECT_TRUE(inner->milliseconds <= outer->milliseconds + 0.001);
    }
    if (worker != nullptr) {
        // 16 zones recorded on worker threads must all be merged into one sample.
        EXPECT_EQ(static_cast<uint64_t>(16), worker->calls);
    }
    EXPECT_TRUE(profiler.frameMilliseconds() >= 0.0);
}

TEST(profiler_disabled_records_nothing) {
    Profiler& profiler = Profiler::instance();
    profiler.setEnabled(false);
    profiler.beginFrame();
    {
        BURHAN_PROFILE("ignored");
    }
    profiler.endFrame();
    EXPECT_EQ(static_cast<size_t>(0), profiler.samples().size());
    profiler.setEnabled(true);
}

// ---------------------------------------------------------------------------------------------
// Integration: the engine frame reports zones and job stats through the existing stats command.
// ---------------------------------------------------------------------------------------------

TEST(engine_frame_reports_profile_zones_and_job_workers) {
    DiskFileSystem assetFs{BURHAN_ASSET_DIR};
    DiskFileSystem projectFs{burhan_test::freshDir("/tmp/burhan_core_stats")};
    projectFs.createDirectories(".");

    NativeBridge bridge;
    Json created = bridge.createEngine(&assetFs, &projectFs);
    EXPECT_TRUE(created["ok"].get<bool>());

    GlApi gl;
    burhan_test::installMockGl(&gl);
    Json surface = bridge.surfaceCreated(1280, 720, burhan_test::mockGlProcLoader, "mock");
    EXPECT_TRUE(surface["ok"].get<bool>());

    // More point lights than the renderer accepts: the engine stages them in its frame arena and
    // must clamp to maxPointLights, not overflow or lose the ones that fit.
    Scene& scene = bridge.session()->engine().scene();
    for (int i = 0; i < 12; ++i) {
        const EntityId id = scene.createEntity("light" + std::to_string(i));
        Entity* entity = scene.find(id);
        entity->light = LightComponent{};
        entity->transform.position = glm::vec3(static_cast<float>(i) * 0.5f, 1.0f, 0.0f);
    }

    // Two frames: the first may be a cold start (shader compile, texture uploads).
    bridge.renderFrame(1.0 / 60.0);
    const Json frame = bridge.renderFrame(1.0 / 60.0);
    EXPECT_TRUE(frame["ready"].get<bool>());
    EXPECT_TRUE(frame["drawCalls"].get<int>() >= 0);

    const Json stats = bridge.command("{\"cmd\":\"status\"}");
    EXPECT_TRUE(stats["ok"].get<bool>());
    const Json& cpu = stats["cpu"];
    EXPECT_TRUE(cpu.is_object());
    EXPECT_TRUE(cpu.contains("frameMs"));
    const Json& zones = cpu["zones"];
    EXPECT_TRUE(zones.is_array());
    bool hasUpdate = false;
    bool hasRender = false;
    for (const auto& zone : zones) {
        const std::string name = zone.value("name", std::string());
        if (name == "update") {
            hasUpdate = true;
        }
        if (name == "render") {
            hasRender = true;
        }
    }
    EXPECT_TRUE(hasUpdate);
    EXPECT_TRUE(hasRender);

    const Json& jobs = stats["jobs"];
    EXPECT_TRUE(jobs.is_object());
    EXPECT_TRUE(jobs["workers"].get<int>() >= 1);
    EXPECT_TRUE(jobs["chunks"].is_number_unsigned());

    const Json& lights = stats["lights"];
    EXPECT_TRUE(lights.is_object());
    EXPECT_EQ(8, lights["point"].get<int>());
    EXPECT_EQ(8, lights["max"].get<int>());
    EXPECT_EQ(static_cast<uint64_t>(0), lights["arenaOverflows"].get<uint64_t>());

    bridge.surfaceDestroyed();
}

// --- P0.5: allocation counters ---

TEST(memory_stats_track_arena_allocation_and_reset) {
    const MemoryStats before = memoryStats();
    {
        Arena arena(1024, "stats-test");
        EXPECT_TRUE(memoryStats().arenas == before.arenas + 1);
        EXPECT_TRUE(memoryStats().capacityBytes == before.capacityBytes + 1024);
        void* block = arena.allocate(128);
        EXPECT_TRUE(block != nullptr);
        EXPECT_TRUE(memoryStats().usedBytes == before.usedBytes + 128);
        EXPECT_TRUE(memoryStats().peakUsedBytes >= before.peakUsedBytes + 128);
        void* second = arena.allocate(64);
        EXPECT_TRUE(second != nullptr);
        EXPECT_TRUE(memoryStats().usedBytes == before.usedBytes + 192);
        arena.reset();
        // Reset returns the bytes but keeps the history: that is what a peak is for.
        EXPECT_TRUE(memoryStats().usedBytes == before.usedBytes);
        EXPECT_TRUE(memoryStats().peakUsedBytes >= before.peakUsedBytes + 192);
    }
    EXPECT_TRUE(memoryStats().arenas == before.arenas);
    EXPECT_TRUE(memoryStats().capacityBytes == before.capacityBytes);
    EXPECT_TRUE(memoryStats().usedBytes == before.usedBytes);
}

TEST(memory_stats_count_overflows_without_leaking_bytes) {
    const MemoryStats before = memoryStats();
    Arena arena(64, "overflow-test");
    EXPECT_TRUE(arena.allocate(1024) == nullptr);
    EXPECT_TRUE(arena.overflows() == 1);
    EXPECT_TRUE(memoryStats().overflows == before.overflows + 1);
    EXPECT_TRUE(memoryStats().usedBytes == before.usedBytes);  // a refusal costs nothing
}

TEST(memory_stats_aggregate_across_arenas_and_survive_reset_of_peaks) {
    const MemoryStats baseline = memoryStats();
    Arena first(256, "aggregate-a");
    Arena second(512, "aggregate-b");
    EXPECT_TRUE(first.allocate(100) != nullptr);
    EXPECT_TRUE(second.allocate(200) != nullptr);
    const MemoryStats stats = memoryStats();
    // Monotonic totals only: worker threads from earlier tests may still be tearing arenas down, so
    // an absolute live-bytes assertion here would be a race dressed up as a test.
    EXPECT_TRUE(stats.allocations >= baseline.allocations + 2);
    EXPECT_TRUE(stats.peakUsedBytes >= baseline.peakUsedBytes);
    EXPECT_TRUE(first.used() == 100 && second.used() == 200);
    EXPECT_TRUE(stats.capacityBytes >= 768);
    resetMemoryPeaks();
    const MemoryStats afterReset = memoryStats();
    EXPECT_TRUE(afterReset.peakUsedBytes == afterReset.usedBytes);
    EXPECT_TRUE(afterReset.allocations == 0);
    // Live bytes are not history: a reset must not pretend the arenas are empty.
    EXPECT_TRUE(afterReset.usedBytes == stats.usedBytes);
    EXPECT_TRUE(afterReset.peakUsedBytes >= afterReset.usedBytes);
}

// ---------------------------------------------------------------------------------------------
// Engine lifecycle primitives (Core Architecture Task 1): state machine, app lifecycle, init graph,
// operation gate and the JNI handle registry. Engine-level behaviour is in test_native_bridge.cpp.
// ---------------------------------------------------------------------------------------------

namespace {

using burhan::EngineState;

const EngineState kAllEngineStates[] = {EngineState::Uninitialized, EngineState::Initializing,
                                        EngineState::Initialized,   EngineState::Running,
                                        EngineState::Paused,        EngineState::Stopping,
                                        EngineState::Stopped,       EngineState::Failed};

// The complete set of allowed edges. The table in engine_lifecycle.hpp must match this exactly.
const std::pair<EngineState, EngineState> kAllowedEdges[] = {
    {EngineState::Uninitialized, EngineState::Initializing}, {EngineState::Initializing, EngineState::Initialized},
    {EngineState::Initializing, EngineState::Failed},        {EngineState::Initialized, EngineState::Running},
    {EngineState::Initialized, EngineState::Stopping},       {EngineState::Initialized, EngineState::Failed},
    {EngineState::Running, EngineState::Paused},             {EngineState::Running, EngineState::Stopping},
    {EngineState::Running, EngineState::Failed},             {EngineState::Paused, EngineState::Running},
    {EngineState::Paused, EngineState::Stopping},            {EngineState::Paused, EngineState::Failed},
    {EngineState::Stopping, EngineState::Initialized},       {EngineState::Stopping, EngineState::Stopped},
    {EngineState::Stopped, EngineState::Initializing},       {EngineState::Failed, EngineState::Stopping},
};

bool isAllowedEdge(EngineState from, EngineState to) {
    for (const auto& edge : kAllowedEdges) {
        if (edge.first == from && edge.second == to) {
            return true;
        }
    }
    return false;
}

std::string joinNames(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& name : names) {
        out += (out.empty() ? "" : ",") + name;
    }
    return out;
}

// Records every init and teardown call so ordering can be asserted exactly.
struct StageLog {
    std::vector<std::string> events;
};

InitStage recordingStage(const std::string& name, std::vector<std::string> deps, StageLog* log,
                         bool fail = false) {
    InitStage stage;
    stage.name = name;
    stage.dependsOn = std::move(deps);
    stage.init = [log, name, fail] {
        log->events.push_back("init:" + name);
        return fail ? Status::failure(name + " injected") : Status::success();
    };
    stage.teardown = [log, name] { log->events.push_back("down:" + name); };
    return stage;
}

}  // namespace

TEST(lifecycle_transition_table_matches_the_documented_edges) {
    int allowed = 0;
    for (EngineState from : kAllEngineStates) {
        for (EngineState to : kAllEngineStates) {
            const bool expected = isAllowedEdge(from, to);
            EXPECT_TRUE(isValidEngineTransition(from, to) == expected);
            allowed += expected ? 1 : 0;
        }
    }
    EXPECT_EQ(16, allowed);
    EXPECT_STREQ("Failed", std::string(engineStateName(EngineState::Failed)));
}

TEST(lifecycle_rejects_invalid_transitions_and_keeps_state) {
    EngineLifecycle lifecycle;
    EXPECT_FALSE(lifecycle.transition(EngineState::Running).ok);  // Uninitialized -> Running
    EXPECT_TRUE(lifecycle.state() == EngineState::Uninitialized);
    EXPECT_TRUE(lifecycle.transition(EngineState::Initializing).ok);
    EXPECT_TRUE(lifecycle.transition(EngineState::Initialized).ok);
    EXPECT_FALSE(lifecycle.transition(EngineState::Initializing).ok);  // duplicate init
    EXPECT_FALSE(lifecycle.transition(EngineState::Failed).ok);        // must go through fail()
    EXPECT_TRUE(lifecycle.state() == EngineState::Initialized);
    EXPECT_EQ(3u, lifecycle.rejectedTransitions());
    EXPECT_TRUE(lifecycle.transition(EngineState::Running).ok);
    EXPECT_TRUE(lifecycle.transition(EngineState::Stopping).ok);
    EXPECT_TRUE(lifecycle.transition(EngineState::Stopped).ok);
    EXPECT_FALSE(lifecycle.transition(EngineState::Running).ok);  // Stopped -> Running
    EXPECT_TRUE(lifecycle.state() == EngineState::Stopped);
    EXPECT_EQ(5u, lifecycle.transitions());
}

TEST(lifecycle_fail_records_reason_and_only_from_failable_states) {
    EngineLifecycle lifecycle;
    EXPECT_FALSE(lifecycle.fail("never started").ok);  // Uninitialized cannot fail
    EXPECT_TRUE(lifecycle.transition(EngineState::Initializing).ok);
    EXPECT_TRUE(lifecycle.fail("disk full").ok);
    EXPECT_TRUE(lifecycle.state() == EngineState::Failed);
    EXPECT_STREQ("disk full", lifecycle.lastFailure());
    // Failed accepts only teardown: no live or init transition may leave it.
    EXPECT_FALSE(lifecycle.transition(EngineState::Initialized).ok);
    EXPECT_FALSE(lifecycle.transition(EngineState::Initializing).ok);
    EXPECT_FALSE(lifecycle.transition(EngineState::Running).ok);
    EXPECT_TRUE(lifecycle.transition(EngineState::Stopping).ok);
    EXPECT_TRUE(lifecycle.transition(EngineState::Stopped).ok);
    EXPECT_TRUE(lifecycle.transition(EngineState::Initializing).ok);
    EXPECT_STREQ("", lifecycle.lastFailure());  // a new attempt starts with a clean record
}

TEST(lifecycle_live_and_operational_predicates_match_the_state_rules) {
    EXPECT_FALSE(isLiveState(EngineState::Initializing));
    EXPECT_TRUE(isLiveState(EngineState::Initialized));
    EXPECT_TRUE(isLiveState(EngineState::Running));
    EXPECT_TRUE(isLiveState(EngineState::Paused));
    EXPECT_FALSE(isLiveState(EngineState::Failed));
    EXPECT_FALSE(isLiveState(EngineState::Stopped));
    // Scene load and save are allowed during init, so they are operational but not live.
    EXPECT_TRUE(isOperationalState(EngineState::Initializing));
    EXPECT_FALSE(isOperationalState(EngineState::Stopping));
    EXPECT_FALSE(isOperationalState(EngineState::Failed));
}

TEST(app_lifecycle_is_idempotent_and_independent_of_engine_state) {
    AppLifecycle app;
    EXPECT_TRUE(app.state() == AppState::Foreground);
    EXPECT_FALSE(app.set(AppState::Foreground));  // same state: no change
    EXPECT_TRUE(app.set(AppState::Background));
    EXPECT_FALSE(app.set(AppState::Background));  // repeated event
    EXPECT_EQ(1u, app.changes());
    EXPECT_STREQ("Background", std::string(appStateName(app.state())));
    // App events never move the engine state by themselves.
    EngineLifecycle lifecycle;
    EXPECT_TRUE(lifecycle.state() == EngineState::Uninitialized);
}

TEST(init_graph_plans_by_dependency_with_registration_tie_break) {
    StageLog log;
    InitGraph graph;
    EXPECT_TRUE(graph.add(recordingStage("scene", {"assets", "scripting"}, &log)).ok);
    EXPECT_TRUE(graph.add(recordingStage("jobs", {}, &log)).ok);
    EXPECT_TRUE(graph.add(recordingStage("physics", {}, &log)).ok);
    EXPECT_TRUE(graph.add(recordingStage("scripting", {"physics"}, &log)).ok);
    EXPECT_TRUE(graph.add(recordingStage("assets", {}, &log)).ok);
    std::vector<std::string> order;
    EXPECT_TRUE(graph.plan(&order).ok);
    // Among ready stages the earliest registered goes first; dependencies always win.
    EXPECT_STREQ("jobs,physics,scripting,assets,scene", joinNames(order));
    // Planning is pure: the same registrations give the same plan every time.
    std::vector<std::string> again;
    EXPECT_TRUE(graph.plan(&again).ok);
    EXPECT_STREQ(joinNames(order), joinNames(again));
}

TEST(init_graph_rejects_bad_registrations_cycles_and_unknown_dependencies) {
    StageLog log;
    InitGraph graph;
    InitStage nameless = recordingStage("", {}, &log);
    EXPECT_FALSE(graph.add(std::move(nameless)).ok);
    InitStage noInit = recordingStage("noinit", {}, &log);
    noInit.init = nullptr;
    EXPECT_FALSE(graph.add(std::move(noInit)).ok);
    EXPECT_TRUE(graph.add(recordingStage("a", {}, &log)).ok);
    EXPECT_FALSE(graph.add(recordingStage("a", {}, &log)).ok);  // duplicate name

    InitGraph unknown;
    EXPECT_TRUE(unknown.add(recordingStage("x", {"missing"}, &log)).ok);
    EXPECT_FALSE(unknown.plan(nullptr).ok);

    InitGraph self;
    EXPECT_TRUE(self.add(recordingStage("loop", {"loop"}, &log)).ok);
    EXPECT_FALSE(self.plan(nullptr).ok);

    InitGraph cycle;
    EXPECT_TRUE(cycle.add(recordingStage("p", {"q"}, &log)).ok);
    EXPECT_TRUE(cycle.add(recordingStage("q", {"p"}, &log)).ok);
    EXPECT_TRUE(cycle.add(recordingStage("free", {}, &log)).ok);
    std::vector<std::string> order;
    const Status planned = cycle.plan(&order);
    EXPECT_FALSE(planned.ok);
    EXPECT_TRUE(planned.error.find("p, q") != std::string::npos);  // names the cycle, not the free stage
    EXPECT_TRUE(log.events.empty());  // nothing ever ran
}

TEST(init_graph_runs_stages_in_order_and_reports_success) {
    StageLog log;
    InitGraph graph;
    EXPECT_TRUE(graph.add(recordingStage("a", {}, &log)).ok);
    EXPECT_TRUE(graph.add(recordingStage("b", {"a"}, &log)).ok);
    const InitReport report = graph.run();
    EXPECT_TRUE(report.ok);
    EXPECT_STREQ("init:a,init:b", joinNames(log.events));
    EXPECT_EQ(2u, report.stages.size());
    EXPECT_TRUE(report.stages[0].outcome == StageOutcome::Ok);
    EXPECT_TRUE(report.stages[1].outcome == StageOutcome::Ok);
    EXPECT_TRUE(report.rolledBack.empty());
}

TEST(init_graph_failure_rolls_back_started_stages_in_reverse_and_skips_the_rest) {
    StageLog log;
    InitGraph graph;
    EXPECT_TRUE(graph.add(recordingStage("a", {}, &log)).ok);
    EXPECT_TRUE(graph.add(recordingStage("b", {"a"}, &log)).ok);
    EXPECT_TRUE(graph.add(recordingStage("c", {"b"}, &log, /*fail=*/true)).ok);
    EXPECT_TRUE(graph.add(recordingStage("d", {"c"}, &log)).ok);
    const InitReport report = graph.run();
    EXPECT_FALSE(report.ok);
    EXPECT_STREQ("c", report.failedStage);
    // The failed stage is torn down too: it may have partly initialised.
    EXPECT_STREQ("init:a,init:b,init:c,down:c,down:b,down:a", joinNames(log.events));
    EXPECT_STREQ("c,b,a", joinNames(report.rolledBack));
    EXPECT_TRUE(report.stages[0].outcome == StageOutcome::Ok);
    EXPECT_TRUE(report.stages[2].outcome == StageOutcome::Failed);
    EXPECT_TRUE(report.stages[3].outcome == StageOutcome::NotRun);
    EXPECT_STREQ("stage 'c' failed: c injected", report.error);
    // Rollback already happened, so a later teardown must not tear anything down a second time.
    EXPECT_TRUE(graph.teardown().empty());
    EXPECT_EQ(6u, log.events.size());
}

TEST(init_graph_teardown_is_reverse_ordered_and_idempotent) {
    StageLog log;
    InitGraph graph;
    EXPECT_TRUE(graph.add(recordingStage("jobs", {}, &log)).ok);
    EXPECT_TRUE(graph.add(recordingStage("scripts", {"jobs"}, &log)).ok);
    EXPECT_TRUE(graph.add(recordingStage("scene", {"scripts"}, &log)).ok);
    EXPECT_TRUE(graph.run().ok);
    const std::vector<std::string> first = graph.teardown();
    EXPECT_STREQ("scene,scripts,jobs", joinNames(first));  // dependents first
    EXPECT_STREQ("init:jobs,init:scripts,init:scene,down:scene,down:scripts,down:jobs", joinNames(log.events));
    // Repeated shutdown: no second teardown, no crash.
    EXPECT_TRUE(graph.teardown().empty());
    EXPECT_FALSE(graph.hasStarted());
    EXPECT_EQ(6u, log.events.size());
}

TEST(init_graph_marks_stages_with_warnings_as_degraded) {
    InitGraph graph;
    InitStage stage;
    stage.name = "scripting";
    stage.init = [&graph] {
        graph.warn("lua unavailable");
        return Status::success();
    };
    EXPECT_TRUE(graph.add(std::move(stage)).ok);
    const InitReport report = graph.run();
    EXPECT_TRUE(report.ok);  // degraded is still a successful start
    EXPECT_TRUE(report.stages[0].outcome == StageOutcome::Degraded);
    EXPECT_EQ(1u, report.stages[0].warnings.size());
    graph.warn("outside run is ignored");
    EXPECT_EQ(1u, graph.lastReport().stages[0].warnings.size());
    graph.teardown();
}

TEST(init_graph_refuses_registration_while_stages_are_started) {
    StageLog log;
    InitGraph graph;
    EXPECT_TRUE(graph.add(recordingStage("a", {}, &log)).ok);
    EXPECT_TRUE(graph.run().ok);
    EXPECT_FALSE(graph.add(recordingStage("late", {}, &log)).ok);
    graph.teardown();
    EXPECT_TRUE(graph.add(recordingStage("late", {}, &log)).ok);  // allowed again once torn down
}

TEST(operation_gate_refuses_new_work_after_close_and_drains_in_flight) {
    OperationGate gate;
    EXPECT_TRUE(gate.enter());
    EXPECT_EQ(1u, gate.inFlight());
    std::atomic<bool> releasedWhenDrainReturned{false};
    std::atomic<bool> released{false};
    std::thread closer([&] {
        gate.closeAndDrain();
        releasedWhenDrainReturned = released.load();
    });
    while (!gate.closed()) {
        std::this_thread::yield();
    }
    EXPECT_FALSE(gate.enter());  // closed: new work is refused while the in-flight call finishes
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    released = true;
    gate.leave();
    closer.join();
    EXPECT_TRUE(releasedWhenDrainReturned.load());  // closeAndDrain returned only after leave()
    EXPECT_EQ(0u, gate.inFlight());
    EXPECT_FALSE(gate.enter());
}

namespace {
struct TrackedObject {
    std::shared_ptr<int> destroyed;  // set after construction, so temporaries never count
    int value = 0;
    ~TrackedObject() {
        if (destroyed) {
            ++*destroyed;
        }
    }
};
}  // namespace

TEST(handle_registry_ids_are_nonzero_unique_and_never_reused) {
    HandleRegistry<int> registry;
    const auto first = registry.insert(std::make_unique<int>(1));
    const auto second = registry.insert(std::make_unique<int>(2));
    EXPECT_TRUE(first != 0);
    EXPECT_TRUE(second != first);
    EXPECT_TRUE(registry.destroy(first));
    const auto third = registry.insert(std::make_unique<int>(3));
    EXPECT_TRUE(third != first);  // a stale handle can never resolve to the new engine
    {
        auto stale = registry.acquire(first);
        EXPECT_FALSE(stale);
        auto live = registry.acquire(second);
        EXPECT_TRUE(live);
        EXPECT_EQ(2, *live);
    }
    EXPECT_FALSE(registry.acquire(0));
    EXPECT_FALSE(registry.destroy(first));  // second destroy is a reported no-op
    EXPECT_FALSE(registry.destroy(0));
    EXPECT_EQ(2u, registry.size());
}

TEST(handle_registry_destroy_waits_for_in_flight_leases_and_frees_once) {
    auto destroyed = std::make_shared<int>(0);
    HandleRegistry<TrackedObject> registry;
    auto object = std::make_unique<TrackedObject>();
    object->destroyed = destroyed;
    object->value = 7;
    const auto id = registry.insert(std::move(object));
    std::atomic<bool> destroyReturned{false};
    std::thread destroyer;
    {
        auto lease = registry.acquire(id);
        EXPECT_TRUE(lease);
        destroyer = std::thread([&] {
            registry.destroy(id);
            destroyReturned = true;
        });
        // Wait until the destroy has claimed the entry, then prove it cannot finish under the lease.
        while (registry.contains(id)) {
            std::this_thread::yield();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        EXPECT_FALSE(destroyReturned.load());
        EXPECT_EQ(0, *destroyed);          // the object is still alive while leased
        EXPECT_EQ(7, lease->value);
        auto refused = registry.acquire(id);  // no new lease once destroy has started
        EXPECT_FALSE(refused);
    }
    destroyer.join();
    EXPECT_TRUE(destroyReturned.load());
    EXPECT_EQ(1, *destroyed);  // exactly one destructor run
    EXPECT_EQ(0u, registry.size());
}
