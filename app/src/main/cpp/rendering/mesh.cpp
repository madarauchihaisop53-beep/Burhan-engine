#include "rendering/mesh.hpp"

#include <cstddef>

namespace burhan {

uint32_t MeshData::triangleCount() const {
    return topology == PrimitiveTopology::Triangles ? static_cast<uint32_t>(indices.size() / 3) : 0u;
}

void MeshData::computeBounds() {
    bounds = AABB{};
    for (const auto& v : vertices) {
        bounds.grow(v.position);
    }
}

void MeshData::computeNormals() {
    for (auto& v : vertices) {
        v.normal = glm::vec3(0.0f);
    }
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        Vertex& a = vertices[indices[i]];
        Vertex& b = vertices[indices[i + 1]];
        Vertex& c = vertices[indices[i + 2]];
        const glm::vec3 n = glm::cross(b.position - a.position, c.position - a.position);
        a.normal += n;
        b.normal += n;
        c.normal += n;
    }
    for (auto& v : vertices) {
        const float len = glm::length(v.normal);
        v.normal = len > 1e-8f ? v.normal / len : glm::vec3(0.0f, 1.0f, 0.0f);
    }
}

void MeshData::computeTangents() {
    std::vector<glm::vec3> tan(vertices.size(), glm::vec3(0.0f));
    std::vector<glm::vec3> bitan(vertices.size(), glm::vec3(0.0f));
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const uint32_t i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
        const glm::vec3 e1 = vertices[i1].position - vertices[i0].position;
        const glm::vec3 e2 = vertices[i2].position - vertices[i0].position;
        const glm::vec2 d1 = vertices[i1].uv - vertices[i0].uv;
        const glm::vec2 d2 = vertices[i2].uv - vertices[i0].uv;
        const float det = d1.x * d2.y - d2.x * d1.y;
        if (std::fabs(det) < 1e-8f) {
            continue;
        }
        const float r = 1.0f / det;
        const glm::vec3 t = (e1 * d2.y - e2 * d1.y) * r;
        const glm::vec3 b = (e2 * d1.x - e1 * d2.x) * r;
        tan[i0] += t;
        tan[i1] += t;
        tan[i2] += t;
        bitan[i0] += b;
        bitan[i1] += b;
        bitan[i2] += b;
    }
    for (size_t i = 0; i < vertices.size(); ++i) {
        const glm::vec3 n = vertices[i].normal;
        glm::vec3 t = tan[i];
        if (glm::length(t) < 1e-8f) {
            vertices[i].tangent = glm::vec3(1.0f, 0.0f, 0.0f);
            continue;
        }
        t = glm::normalize(t - n * glm::dot(n, t));  // Gram-Schmidt against the normal
        vertices[i].tangent = t;
    }
}

bool GpuMesh::upload(rhi::Device& device, const MeshData& data, std::string* error) {
    if (data.vertices.empty() || data.indices.empty()) {
        if (error != nullptr) {
            *error = "mesh has no geometry";
        }
        return false;
    }
    destroy();
    device_ = &device;
    bounds_ = data.bounds.valid ? data.bounds : AABB{};
    if (!bounds_.valid) {
        AABB computed;
        for (const auto& v : data.vertices) {
            computed.grow(v.position);
        }
        bounds_ = computed;
    }
    topology_ = data.topology;
    indexCount_ = static_cast<uint32_t>(data.indices.size());

    rhi::BufferDesc vertexDesc;
    vertexDesc.usage = rhi::BufferUsage::Vertex;
    vertexDesc.bytes = data.vertices.size() * sizeof(Vertex);
    vertexDesc.data = data.vertices.data();
    vbo_ = device.createBuffer(vertexDesc, error);
    if (!vbo_) {
        destroy();
        return false;
    }

    rhi::BufferDesc indexDesc;
    indexDesc.usage = rhi::BufferUsage::Index;
    indexDesc.bytes = data.indices.size() * sizeof(uint32_t);
    indexDesc.data = data.indices.data();
    ibo_ = device.createBuffer(indexDesc, error);
    if (!ibo_) {
        destroy();
        return false;
    }

    rhi::VertexArrayDesc arrayDesc;
    arrayDesc.vertexBuffer = vbo_;
    arrayDesc.indexBuffer = ibo_;
    arrayDesc.stride = static_cast<uint32_t>(sizeof(Vertex));
    const struct {
        uint8_t location;
        uint8_t components;
        size_t offset;
    } layout[] = {
        {kAttribPosition, 3, offsetof(Vertex, position)},
        {kAttribNormal, 3, offsetof(Vertex, normal)},
        {kAttribUv, 2, offsetof(Vertex, uv)},
        {kAttribTangent, 3, offsetof(Vertex, tangent)},
    };
    for (const auto& attribute : layout) {
        rhi::VertexAttribute& out = arrayDesc.attributes[arrayDesc.attributeCount++];
        out.location = attribute.location;
        out.components = attribute.components;
        out.offset = static_cast<uint32_t>(attribute.offset);
    }
    vao_ = device.createVertexArray(arrayDesc, error);
    if (!vao_) {
        destroy();
        return false;
    }
    return true;
}

void GpuMesh::draw(rhi::CmdList& commands) const {
    commands.drawIndexed(vao_, static_cast<int>(indexCount_), topology_ == PrimitiveTopology::Lines);
}

void GpuMesh::destroy() {
    if (device_ == nullptr) {
        return;
    }
    if (vao_) {
        device_->destroyVertexArray(vao_);
        vao_ = {};
    }
    if (ibo_) {
        device_->destroyBuffer(ibo_);
        ibo_ = {};
    }
    if (vbo_) {
        device_->destroyBuffer(vbo_);
        vbo_ = {};
    }
    device_ = nullptr;
}


}  // namespace burhan
