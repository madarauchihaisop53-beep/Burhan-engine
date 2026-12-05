// Independent Session-5 probe: Logger::minLevel_ is written without the mutex.
// Mirrors the engine's own wiring (engine.cpp:126-139): a config listener for
// "core.logLevel" calls Logger::instance().setMinLevel(...). Config listeners run
// on the *calling* thread (ConfigRegistry::dispatchNotifications, outside the lock),
// so any thread that sets core.logLevel races every thread that logs.
#include "core/config.hpp"
#include "core/error.hpp"
#include "core/log.hpp"
#include <atomic>
#include <string>
#include <thread>
#include <vector>

using namespace burhan;

int main() {
    config::ConfigRegistry registry;
    config::registerEngineDefaultConfig(registry);

    static int fired = 0;
    auto firedCount = [] { return fired; };
    // Exactly the engine's listener body (engine.cpp:129-133).
    auto listener = registry.addListener([](const config::ConfigChangeEvent& event) {
        if (event.key == "core.logLevel") {
            if (auto lvl = event.newValue.asString()) {
                ++fired; Logger::instance().setMinLevel(*lvl == "error" ? LogLevel::Error : LogLevel::Debug);
            }
        }
    });

    std::atomic<bool> stop{false};

    // Worker threads logging concurrently (job system / render threads do this).
    std::vector<std::thread> loggers;
    for (int i = 0; i < 3; ++i) {
        loggers.emplace_back([&stop, i] {
            while (!stop.load(std::memory_order_relaxed)) {
                BURHAN_INFO("race-probe", "worker " << i << " logging");
            }
        });
    }

    // Another thread toggles the log level through the config registry.
    std::thread setter([&registry, &stop] {
        for (int i = 0; i < 400; ++i) {
            const Status st = registry.setEnum("core.logLevel", (i % 2) ? "error" : "debug");
            if (!st.ok) std::printf("setEnum failed: %s\n", st.error.c_str());
        }
        stop.store(true, std::memory_order_relaxed);
    });

    setter.join();
    for (auto& t : loggers) t.join();
    std::printf("probe finished: listenerFired=%d\n", firedCount());
    return 0;
}
