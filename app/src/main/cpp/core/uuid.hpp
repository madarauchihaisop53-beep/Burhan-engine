// Entity / asset identifiers. Ids are 64-bit and monotonic-ish random so they are
// stable across serialization round trips and safe to use as hash keys.
#pragma once

#include <cstdint>
#include <string>

namespace burhan {

using EntityId = uint64_t;
using AssetId = uint64_t;

constexpr EntityId kInvalidEntity = 0;

class IdGenerator {
public:
    explicit IdGenerator(uint64_t seed = 0x9E3779B97F4A7C15ull) : state_(seed | 1ull) {}
    uint64_t next();
    void setSeed(uint64_t seed) { state_ = seed | 1ull; }

private:
    uint64_t state_;
};

class Ids {
public:
    static EntityId nextEntity();
    static AssetId nextAsset();
    // Test-only deterministic reset so serialization tests are reproducible.
    static void resetForTests(uint64_t seed);

private:
    static IdGenerator& entityGen();
    static IdGenerator& assetGen();
};

// Deterministic id derived from a string (built-in assets, well-known materials).
uint64_t stableAssetId(const std::string& key);

std::string idToHex(uint64_t id);
bool idFromHex(const std::string& hex, uint64_t* out);

}  // namespace burhan
