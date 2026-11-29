#include "core/uuid.hpp"

#include <cstdio>

namespace burhan {

uint64_t IdGenerator::next() {
    // xorshift64*: fast, deterministic, good enough for local ids.
    uint64_t x = state_;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    state_ = x;
    return x * 0x2545F4914F6CDD1Dull;
}

IdGenerator& Ids::entityGen() {
    static IdGenerator gen(0x1234ABCD55AA55AAull);
    return gen;
}

IdGenerator& Ids::assetGen() {
    static IdGenerator gen(0x0F0F0F0FDEADBEEFull);
    return gen;
}

EntityId Ids::nextEntity() { return entityGen().next(); }
AssetId Ids::nextAsset() { return assetGen().next(); }

void Ids::resetForTests(uint64_t seed) {
    entityGen().setSeed(seed);
    assetGen().setSeed(seed ^ 0xDEADBEEFCAFEBABEull);
}

uint64_t stableAssetId(const std::string& key) {
    // FNV-1a 64-bit: stable across platforms and runs.
    uint64_t hash = 1469598103934665603ull;
    for (unsigned char c : key) {
        hash ^= static_cast<uint64_t>(c);
        hash *= 1099511628211ull;
    }
    return hash == 0 ? 1ull : hash;
}

std::string idToHex(uint64_t id) {
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(id));
    return std::string(buffer);
}

bool idFromHex(const std::string& hex, uint64_t* out) {
    if (out == nullptr || hex.empty() || hex.size() > 16) {
        return false;
    }
    uint64_t value = 0;
    for (char c : hex) {
        uint64_t digit;
        if (c >= '0' && c <= '9') {
            digit = static_cast<uint64_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            digit = static_cast<uint64_t>(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            digit = static_cast<uint64_t>(c - 'A' + 10);
        } else {
            return false;
        }
        value = (value << 4) | digit;
    }
    *out = value;
    return true;
}

}  // namespace burhan
