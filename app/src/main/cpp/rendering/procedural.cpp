#include "rendering/procedural.hpp"

#include <cmath>

namespace burhan {
namespace procedural {
namespace {

void addQuad(MeshData& mesh, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d,
             const glm::vec3& n) {
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back(Vertex{a, n, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}});
    mesh.vertices.push_back(Vertex{b, n, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}});
    mesh.vertices.push_back(Vertex{c, n, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f}});
    mesh.vertices.push_back(Vertex{d, n, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}});
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void addLine(MeshData& mesh, const glm::vec3& a, const glm::vec3& b) {
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back(Vertex{a, glm::vec3(0.0f, 1.0f, 0.0f), {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}});
    mesh.vertices.push_back(Vertex{b, glm::vec3(0.0f, 1.0f, 0.0f), {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}});
    mesh.indices.push_back(base);
    mesh.indices.push_back(base + 1);
}

void addBoxWire(MeshData& mesh, const glm::vec3& center, float half) {
    const glm::vec3 c = center;
    const float h = half;
    const glm::vec3 corners[8] = {
        {c.x - h, c.y - h, c.z - h}, {c.x + h, c.y - h, c.z - h}, {c.x + h, c.y + h, c.z - h},
        {c.x - h, c.y + h, c.z - h}, {c.x - h, c.y - h, c.z + h}, {c.x + h, c.y - h, c.z + h},
        {c.x + h, c.y + h, c.z + h}, {c.x - h, c.y + h, c.z + h}};
    const int edges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                              {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& e : edges) {
        addLine(mesh, corners[e[0]], corners[e[1]]);
    }
}

}  // namespace

MeshData cube(float size) {
    MeshData mesh;
    const float h = size * 0.5f;
    // +Z
    addQuad(mesh, {-h, -h, h}, {h, -h, h}, {h, h, h}, {-h, h, h}, {0, 0, 1});
    // -Z
    addQuad(mesh, {h, -h, -h}, {-h, -h, -h}, {-h, h, -h}, {h, h, -h}, {0, 0, -1});
    // +X
    addQuad(mesh, {h, -h, h}, {h, -h, -h}, {h, h, -h}, {h, h, h}, {1, 0, 0});
    // -X
    addQuad(mesh, {-h, -h, -h}, {-h, -h, h}, {-h, h, h}, {-h, h, -h}, {-1, 0, 0});
    // +Y
    addQuad(mesh, {-h, h, h}, {h, h, h}, {h, h, -h}, {-h, h, -h}, {0, 1, 0});
    // -Y
    addQuad(mesh, {-h, -h, -h}, {h, -h, -h}, {h, -h, h}, {-h, -h, h}, {0, -1, 0});
    mesh.computeTangents();
    mesh.computeBounds();
    return mesh;
}

MeshData plane(float size, int subdivisions) {
    MeshData mesh;
    const int n = subdivisions < 1 ? 1 : subdivisions;
    const float step = size / static_cast<float>(n);
    const float origin = -size * 0.5f;
    for (int z = 0; z < n; ++z) {
        for (int x = 0; x < n; ++x) {
            const float x0 = origin + static_cast<float>(x) * step;
            const float z0 = origin + static_cast<float>(z) * step;
            addQuad(mesh, {x0, 0.0f, z0}, {x0 + step, 0.0f, z0}, {x0 + step, 0.0f, z0 + step},
                    {x0, 0.0f, z0 + step}, {0.0f, 1.0f, 0.0f});
        }
    }
    mesh.computeTangents();
    mesh.computeBounds();
    return mesh;
}

MeshData uvSphere(float radius, int segments, int rings) {
    MeshData mesh;
    const int seg = segments < 6 ? 6 : segments;
    const int ring = rings < 3 ? 3 : rings;
    for (int y = 0; y <= ring; ++y) {
        const float v = static_cast<float>(y) / static_cast<float>(ring);
        const float phi = v * kPi;
        for (int x = 0; x <= seg; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(seg);
            const float theta = u * kTwoPi;
            const glm::vec3 normal(std::sin(phi) * std::sin(theta), std::cos(phi), std::sin(phi) * std::cos(theta));
            Vertex vertex;
            vertex.position = normal * radius;
            vertex.normal = normal;
            vertex.uv = {u, v};
            vertex.tangent = glm::normalize(glm::vec3(std::cos(theta), 0.0f, -std::sin(theta)));
            mesh.vertices.push_back(vertex);
        }
    }
    const uint32_t stride = static_cast<uint32_t>(seg + 1);
    for (int y = 0; y < ring; ++y) {
        for (int x = 0; x < seg; ++x) {
            const uint32_t a = static_cast<uint32_t>(y) * stride + static_cast<uint32_t>(x);
            const uint32_t b = a + stride;
            mesh.indices.insert(mesh.indices.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
    }
    mesh.computeBounds();
    return mesh;
}

MeshData cylinder(float radius, float height, int segments) {
    MeshData mesh;
    const int seg = segments < 6 ? 6 : segments;
    const float h = height * 0.5f;
    // Side wall
    for (int i = 0; i <= seg; ++i) {
        const float angle = static_cast<float>(i) / static_cast<float>(seg) * kTwoPi;
        const float cx = std::sin(angle);
        const float cz = std::cos(angle);
        Vertex top;
        top.position = {cx * radius, h, cz * radius};
        top.normal = {cx, 0.0f, cz};
        top.tangent = {cz, 0.0f, -cx};
        Vertex bottom = top;
        bottom.position.y = -h;
        mesh.vertices.push_back(bottom);
        mesh.vertices.push_back(top);
    }
    for (int i = 0; i < seg; ++i) {
        const uint32_t a = static_cast<uint32_t>(i) * 2;
        mesh.indices.insert(mesh.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
    }
    // Caps
    const uint32_t topCenter = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back(Vertex{{0.0f, h, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.5f, 0.5f}, {1.0f, 0.0f, 0.0f}});
    const uint32_t bottomCenter = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back(Vertex{{0.0f, -h, 0.0f}, {0.0f, -1.0f, 0.0f}, {0.5f, 0.5f}, {1.0f, 0.0f, 0.0f}});
    const uint32_t topRing = static_cast<uint32_t>(mesh.vertices.size());
    for (int i = 0; i <= seg; ++i) {
        const float angle = static_cast<float>(i) / static_cast<float>(seg) * kTwoPi;
        const float cx = std::sin(angle);
        const float cz = std::cos(angle);
        mesh.vertices.push_back(Vertex{{cx * radius, h, cz * radius}, {0.0f, 1.0f, 0.0f},
                                       {0.5f + cx * 0.5f, 0.5f + cz * 0.5f}, {1.0f, 0.0f, 0.0f}});
        mesh.vertices.push_back(Vertex{{cx * radius, -h, cz * radius}, {0.0f, -1.0f, 0.0f},
                                       {0.5f + cx * 0.5f, 0.5f - cz * 0.5f}, {1.0f, 0.0f, 0.0f}});
    }
    for (int i = 0; i < seg; ++i) {
        const uint32_t t0 = topRing + static_cast<uint32_t>(i) * 2;
        const uint32_t t1 = t0 + 2;
        mesh.indices.insert(mesh.indices.end(), {topCenter, t1, t0});
        const uint32_t b0 = t0 + 1;
        const uint32_t b1 = t1 + 1;
        mesh.indices.insert(mesh.indices.end(), {bottomCenter, b0, b1});
    }
    mesh.computeBounds();
    return mesh;
}

namespace {
float hash2(int x, int y, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xFFFFFFu) / static_cast<float>(0xFFFFFF);
}

float smoothStep(float t) { return t * t * (3.0f - 2.0f * t); }

float valueNoise(float x, float y, uint32_t seed) {
    const int xi = static_cast<int>(std::floor(x));
    const int yi = static_cast<int>(std::floor(y));
    const float fx = smoothStep(x - static_cast<float>(xi));
    const float fy = smoothStep(y - static_cast<float>(yi));
    const float v00 = hash2(xi, yi, seed);
    const float v10 = hash2(xi + 1, yi, seed);
    const float v01 = hash2(xi, yi + 1, seed);
    const float v11 = hash2(xi + 1, yi + 1, seed);
    const float top = v00 + (v10 - v00) * fx;
    const float bottom = v01 + (v11 - v01) * fx;
    return top + (bottom - top) * fy;
}

float fbm(float x, float y, uint32_t seed, int octaves) {
    float amplitude = 1.0f;
    float frequency = 1.0f;
    float sum = 0.0f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amplitude * valueNoise(x * frequency, y * frequency, seed + static_cast<uint32_t>(i) * 31u);
        norm += amplitude;
        amplitude *= 0.5f;
        frequency *= 2.0f;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}
}  // namespace

MeshData terrain(int resolution, float size, float amplitude, uint32_t seed, int octaves) {
    MeshData mesh;
    const int res = resolution < 4 ? 4 : (resolution > 512 ? 512 : resolution);
    const int oct = octaves < 1 ? 1 : octaves;
    const float step = size / static_cast<float>(res);
    const float origin = -size * 0.5f;
    auto heightAt = [&](float wx, float wz) {
        const float n = fbm(wx * 0.035f, wz * 0.035f, seed, oct);
        // Ridged component adds mountain-like silhouettes near the peaks.
        const float ridge = 1.0f - std::fabs(fbm(wx * 0.012f, wz * 0.012f, seed ^ 0x9E3779B9u, oct) * 2.0f - 1.0f);
        return (n * 0.7f + ridge * 0.3f - 0.5f) * amplitude;
    };
    for (int z = 0; z <= res; ++z) {
        for (int x = 0; x <= res; ++x) {
            const float wx = origin + static_cast<float>(x) * step;
            const float wz = origin + static_cast<float>(z) * step;
            const float h = heightAt(wx, wz);
            const float hx = heightAt(wx + step, wz) - h;
            const float hz = heightAt(wx, wz + step) - h;
            Vertex vertex;
            vertex.position = {wx, h, wz};
            vertex.normal = glm::normalize(glm::vec3(-hx, step, -hz));
            vertex.uv = {static_cast<float>(x) / static_cast<float>(res),
                         static_cast<float>(z) / static_cast<float>(res)};
            vertex.tangent = glm::normalize(glm::vec3(step, 0.0f, 0.0f));
            mesh.vertices.push_back(vertex);
        }
    }
    const uint32_t stride = static_cast<uint32_t>(res + 1);
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const uint32_t a = static_cast<uint32_t>(z) * stride + static_cast<uint32_t>(x);
            const uint32_t b = a + stride;
            mesh.indices.insert(mesh.indices.end(), {a, a + 1, b, a + 1, b + 1, b});
        }
    }
    mesh.computeBounds();
    return mesh;
}

MeshData gridLines(int halfCount, float spacing) {
    MeshData mesh;
    mesh.topology = PrimitiveTopology::Lines;
    const int n = halfCount < 1 ? 1 : halfCount;
    const float extent = static_cast<float>(n) * spacing;
    for (int i = -n; i <= n; ++i) {
        const float p = static_cast<float>(i) * spacing;
        addLine(mesh, {p, 0.0f, -extent}, {p, 0.0f, extent});
        addLine(mesh, {-extent, 0.0f, p}, {extent, 0.0f, p});
    }
    mesh.computeBounds();
    return mesh;
}

MeshData axisLines(float length) {
    MeshData mesh;
    mesh.topology = PrimitiveTopology::Lines;
    addLine(mesh, {0.0f, 0.0f, 0.0f}, {length, 0.0f, 0.0f});
    addLine(mesh, {0.0f, 0.0f, 0.0f}, {0.0f, length, 0.0f});
    addLine(mesh, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, length});
    mesh.computeBounds();
    return mesh;
}

MeshData gizmoArrowMesh(float length) {
    MeshData mesh;
    mesh.topology = PrimitiveTopology::Triangles;
    const float shaftRadius = length * 0.018f;
    const float headLength = length * 0.22f;
    const float headRadius = length * 0.062f;
    const float shaftEnd = length - headLength;

    MeshData shaft = cylinder(shaftRadius, shaftEnd, 12);
    // cylinder() is Y-up; rotate it onto +X.
    glm::mat4 rot = glm::rotate(glm::mat4(1.0f), kPi * 0.5f, glm::vec3(0.0f, 0.0f, 1.0f));
    rot = glm::translate(glm::mat4(1.0f), glm::vec3(shaftEnd * 0.5f, 0.0f, 0.0f)) * rot;
    const uint32_t shaftBase = static_cast<uint32_t>(mesh.vertices.size());
    for (const auto& v : shaft.vertices) {
        Vertex out = v;
        out.position = glm::vec3(rot * glm::vec4(v.position, 1.0f));
        out.normal = glm::normalize(glm::vec3(rot * glm::vec4(v.normal, 0.0f)));
        mesh.vertices.push_back(out);
    }
    for (uint32_t index : shaft.indices) {
        mesh.indices.push_back(shaftBase + index);
    }

    // Cone head
    const int seg = 12;
    const uint32_t apex = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back(Vertex{{length, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.5f, 0.5f}, {0.0f, 1.0f, 0.0f}});
    const uint32_t rimBase = static_cast<uint32_t>(mesh.vertices.size());
    for (int i = 0; i <= seg; ++i) {
        const float angle = static_cast<float>(i) / static_cast<float>(seg) * kTwoPi;
        const float cy = std::sin(angle) * headRadius;
        const float cz = std::cos(angle) * headRadius;
        mesh.vertices.push_back(Vertex{{shaftEnd, cy, cz}, glm::normalize(glm::vec3(1.0f, cy, cz)),
                                       {0.5f, 0.5f}, {0.0f, 1.0f, 0.0f}});
    }
    for (int i = 0; i < seg; ++i) {
        const uint32_t a = rimBase + static_cast<uint32_t>(i);
        const uint32_t b = rimBase + static_cast<uint32_t>(i) + 1;
        mesh.indices.insert(mesh.indices.end(), {apex, b, a});
    }
    mesh.computeBounds();
    return mesh;
}

MeshData gizmoScaleHandleMesh(float length) {
    MeshData mesh;
    mesh.topology = PrimitiveTopology::Lines;
    addLine(mesh, {0.0f, 0.0f, 0.0f}, {length, 0.0f, 0.0f});
    addBoxWire(mesh, {length, 0.0f, 0.0f}, length * 0.045f);
    mesh.computeBounds();
    return mesh;
}

MeshData gizmoRotateRingMesh(float radius, int segments) {
    MeshData mesh;
    mesh.topology = PrimitiveTopology::Lines;
    const int seg = segments < 8 ? 8 : segments;
    glm::vec3 prev(radius, 0.0f, 0.0f);
    for (int i = 1; i <= seg; ++i) {
        const float angle = static_cast<float>(i) / static_cast<float>(seg) * kTwoPi;
        const glm::vec3 p(std::cos(angle) * radius, 0.0f, std::sin(angle) * radius);
        addLine(mesh, prev, p);
        prev = p;
    }
    mesh.computeBounds();
    return mesh;
}

MeshData boxWireLines(float size) {
    MeshData mesh;
    mesh.topology = PrimitiveTopology::Lines;
    addBoxWire(mesh, glm::vec3(0.0f), size * 0.5f);
    mesh.computeBounds();
    return mesh;
}

MeshData fullscreenTriangle() {
    MeshData mesh;
    mesh.vertices.push_back(Vertex{{-1.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}});
    mesh.vertices.push_back(Vertex{{3.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {2.0f, 0.0f}, {1.0f, 0.0f, 0.0f}});
    mesh.vertices.push_back(Vertex{{-1.0f, 3.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 2.0f}, {1.0f, 0.0f, 0.0f}});
    mesh.indices = {0, 1, 2};
    mesh.computeBounds();
    return mesh;
}

}  // namespace procedural
}  // namespace burhan
