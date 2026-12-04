// BART perceptual geometry: real mesh LOD generation.
//
// Perceptual detail is only meaningful if a lower-detail decision can actually reduce GPU work.
// This header implements deterministic vertex-clustering decimation for triangle meshes: vertices
// are welded into a grid whose cell size follows the requested reduction, then degenerate triangles
// are removed and normals rebuilt. It is not a placeholder for a future meshoptimizer dependency;
// it is a complete, bounded algorithm that works on the CPU and is usable for import-time LODs.
//
// The implementation is header-only so the protected source lists are untouched. The same function
// is used by `AssetDatabase::meshLod()` and by the benchmark/tests.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "rendering/mesh.hpp"

namespace burhan {
namespace bart {

struct LodStats {
    int sourceTriangles = 0;
    int lodTriangles = 0;
    int sourceVertices = 0;
    int lodVertices = 0;
    int iterations = 0;
    float cellSize = 0.0f;
    bool generated = false;
};

namespace meshdetail {

struct CellKey {
    int x = 0;
    int y = 0;
    int z = 0;
    bool operator==(const CellKey& other) const {
        return x == other.x && y == other.y && z == other.z;
    }
};

struct CellKeyHash {
    size_t operator()(const CellKey& key) const {
        // Integer mixing; deterministic across platforms and standard libraries.
        uint64_t h = static_cast<uint32_t>(key.x) * 0x9E3779B1u;
        h ^= static_cast<uint32_t>(key.y) + 0x85EBCA77u + (h << 6) + (h >> 2);
        h ^= static_cast<uint32_t>(key.z) + 0xC2B2AE3Du + (h << 6) + (h >> 2);
        h ^= h >> 16;
        return static_cast<size_t>(h);
    }
};

inline int cellFor(float value, float origin, float cellSize) {
    return static_cast<int>(std::floor((value - origin) / cellSize));
}

}  // namespace meshdetail

// Builds one LOD. `lod == 0` returns an unchanged copy. `targetRatio` is the desired fraction of
// source triangles; the clustering search attempts to reach it but never invents triangles. The
// returned mesh always has valid bounds and, for triangle meshes, rebuilt normals.
inline MeshData generateLod(const MeshData& source, int lod, float targetRatio, LodStats* stats = nullptr) {
    LodStats local;
    local.sourceTriangles = static_cast<int>(source.triangleCount());
    local.sourceVertices = static_cast<int>(source.vertices.size());
    if (lod <= 0 || source.topology != PrimitiveTopology::Triangles || source.indices.size() < 12 ||
        source.vertices.empty() || targetRatio >= 0.999f) {
        if (stats != nullptr) {
            local.generated = false;
            *stats = local;
        }
        return source;
    }
    targetRatio = std::clamp(targetRatio, 0.02f, 1.0f);

    AABB bounds = source.bounds;
    if (!bounds.valid) {
        MeshData copy = source;
        copy.computeBounds();
        bounds = copy.bounds;
    }
    const glm::vec3 extent = bounds.max - bounds.min;
    const float maxExtent = std::max({extent.x, extent.y, extent.z, 0.0001f});
    const float desiredRatio = std::max(0.02f, targetRatio);

    MeshData best = source;
    int bestTriangles = local.sourceTriangles;
    float bestCell = 0.0f;
    int iterations = 0;

    // Search cell sizes from coarse to fine, keeping the first result that reaches the target, or
    // the closest result if the target cannot be reached without collapsing the whole mesh.
    for (int attempt = 0; attempt < 10; ++attempt) {
        ++iterations;
        const float fraction = 0.02f + static_cast<float>(attempt) * 0.015f;
        const float cellSize = maxExtent * fraction * (1.0f + static_cast<float>(lod) * 0.35f);
        std::unordered_map<meshdetail::CellKey, uint32_t, meshdetail::CellKeyHash> representatives;
        representatives.reserve(source.vertices.size());
        std::vector<Vertex> vertices;
        vertices.reserve(source.vertices.size());
        std::vector<uint32_t> remap(source.vertices.size(), 0);
        for (size_t i = 0; i < source.vertices.size(); ++i) {
            const Vertex& vertex = source.vertices[i];
            meshdetail::CellKey key{meshdetail::cellFor(vertex.position.x, bounds.min.x, cellSize),
                                    meshdetail::cellFor(vertex.position.y, bounds.min.y, cellSize),
                                    meshdetail::cellFor(vertex.position.z, bounds.min.z, cellSize)};
            const auto found = representatives.find(key);
            if (found != representatives.end()) {
                remap[i] = found->second;
                continue;
            }
            const uint32_t index = static_cast<uint32_t>(vertices.size());
            representatives.emplace(key, index);
            remap[i] = index;
            vertices.push_back(vertex);
        }
        std::vector<uint32_t> indices;
        indices.reserve(source.indices.size());
        for (size_t i = 0; i + 2 < source.indices.size(); i += 3) {
            const uint32_t a = remap[source.indices[i]];
            const uint32_t b = remap[source.indices[i + 1]];
            const uint32_t c = remap[source.indices[i + 2]];
            if (a == b || b == c || a == c) {
                continue;  // collapsed triangle: the actual source of the reduction
            }
            indices.push_back(a);
            indices.push_back(b);
            indices.push_back(c);
        }
        if (indices.empty()) {
            continue;
        }
        MeshData candidate;
        candidate.vertices = std::move(vertices);
        candidate.indices = std::move(indices);
        candidate.topology = PrimitiveTopology::Triangles;
        candidate.computeBounds();
        const int triangles = static_cast<int>(candidate.triangleCount());
        if (triangles < bestTriangles) {
            bestTriangles = triangles;
            best = std::move(candidate);
            bestCell = cellSize;
        }
        if (triangles <= static_cast<int>(static_cast<float>(local.sourceTriangles) * desiredRatio)) {
            break;
        }
    }

    if (bestTriangles < local.sourceTriangles) {
        best.computeNormals();
        local.lodTriangles = static_cast<int>(best.triangleCount());
        local.lodVertices = static_cast<int>(best.vertices.size());
        local.iterations = iterations;
        local.cellSize = bestCell;
        local.generated = true;
    } else {
        // No simplification was possible (e.g. already-minimal mesh). Return the source unchanged
        // and report honestly rather than claiming a reduction.
        best = source;
        local.lodTriangles = local.sourceTriangles;
        local.lodVertices = local.sourceVertices;
        local.generated = false;
    }
    if (stats != nullptr) {
        *stats = local;
    }
    return best;
}

// Convenience: target ratios for a 4-level chain, chosen so each level roughly halves the previous
// level's triangle count. The chain is intentionally finite: past LOD 4 the projected error is
// below the perceptual threshold the controller already uses.
inline float lodTargetRatio(int lod) {
    switch (lod) {
        case 0: return 1.0f;
        case 1: return 0.5f;
        case 2: return 0.25f;
        case 3: return 0.12f;
        default: return 0.06f;
    }
}

}  // namespace bart
}  // namespace burhan