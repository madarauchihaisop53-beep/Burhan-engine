// Vertex format, CPU mesh data and GPU buffer objects.
// Fixed attribute layout (location 0..3) is shared by every engine shader.
#pragma once

#include <cstdint>
#include <vector>

#include "math/math.hpp"
#include "rhi/cmd_list.hpp"
#include "rhi/rhi.hpp"

namespace burhan {

struct Vertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv{0.0f};
    glm::vec3 tangent{1.0f, 0.0f, 0.0f};
};

enum class PrimitiveTopology : uint8_t { Triangles = 0, Lines = 1 };

struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    PrimitiveTopology topology = PrimitiveTopology::Triangles;
    AABB bounds;

    void computeBounds();
    void computeNormals();
    void computeTangents();
    uint32_t triangleCount() const;
};

constexpr int kVertexAttributeCount = 4;
constexpr uint32_t kAttribPosition = 0;
constexpr uint32_t kAttribNormal = 1;
constexpr uint32_t kAttribUv = 2;
constexpr uint32_t kAttribTangent = 3;

class GpuMesh {
public:
    GpuMesh() = default;
    ~GpuMesh() = default;
    GpuMesh(const GpuMesh&) = delete;
    GpuMesh& operator=(const GpuMesh&) = delete;

    bool upload(rhi::Device& device, const MeshData& data, std::string* error);
    void destroy();
    void draw(rhi::CmdList& commands) const;

    bool valid() const { return static_cast<bool>(vao_); }
    uint32_t indexCount() const { return indexCount_; }
    uint32_t triangleCount() const { return topology_ == PrimitiveTopology::Triangles ? indexCount_ / 3u : 0u; }
    PrimitiveTopology topology() const { return topology_; }
    const AABB& bounds() const { return bounds_; }

private:
    rhi::Device* device_ = nullptr;
    rhi::BufferHandle vbo_{};
    rhi::BufferHandle ibo_{};
    rhi::VertexArrayHandle vao_{};
    uint32_t indexCount_ = 0;
    PrimitiveTopology topology_ = PrimitiveTopology::Triangles;
    AABB bounds_;
};

}  // namespace burhan
