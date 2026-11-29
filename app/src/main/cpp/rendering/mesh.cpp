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

bool GpuMesh::upload(const GlApi& gl, const MeshData& data, std::string* error) {
    if (data.vertices.empty() || data.indices.empty()) {
        if (error != nullptr) {
            *error = "mesh has no geometry";
        }
        return false;
    }
    destroy(gl);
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

    gl.GenVertexArrays(1, &vao_);
    gl.GenBuffers(1, &vbo_);
    gl.GenBuffers(1, &ibo_);
    if (vao_ == 0 || vbo_ == 0 || ibo_ == 0) {
        if (error != nullptr) {
            *error = "GL buffer allocation failed";
        }
        destroy(gl);
        return false;
    }

    gl.BindVertexArray(vao_);
    gl.BindBuffer(gl::kArrayBuffer, vbo_);
    gl.BufferData(gl::kArrayBuffer,
                  static_cast<gl::Uintptr>(data.vertices.size() * sizeof(Vertex)),
                  data.vertices.data(), gl::kStaticDraw);

    const gl::Sizei stride = static_cast<gl::Sizei>(sizeof(Vertex));
    gl.EnableVertexAttribArray(kAttribPosition);
    gl.VertexAttribPointer(kAttribPosition, 3, gl::kFloatType, 0, stride,
                           reinterpret_cast<const void*>(offsetof(Vertex, position)));
    gl.EnableVertexAttribArray(kAttribNormal);
    gl.VertexAttribPointer(kAttribNormal, 3, gl::kFloatType, 0, stride,
                           reinterpret_cast<const void*>(offsetof(Vertex, normal)));
    gl.EnableVertexAttribArray(kAttribUv);
    gl.VertexAttribPointer(kAttribUv, 2, gl::kFloatType, 0, stride,
                           reinterpret_cast<const void*>(offsetof(Vertex, uv)));
    gl.EnableVertexAttribArray(kAttribTangent);
    gl.VertexAttribPointer(kAttribTangent, 3, gl::kFloatType, 0, stride,
                           reinterpret_cast<const void*>(offsetof(Vertex, tangent)));

    gl.BindBuffer(gl::kElementArrayBuffer, ibo_);
    gl.BufferData(gl::kElementArrayBuffer,
                  static_cast<gl::Uintptr>(data.indices.size() * sizeof(uint32_t)),
                  data.indices.data(), gl::kStaticDraw);
    gl.BindVertexArray(0);
    return true;
}

void GpuMesh::destroy(const GlApi& gl) {
    if (ibo_ != 0) {
        gl.DeleteBuffers(1, &ibo_);
        ibo_ = 0;
    }
    if (vbo_ != 0) {
        gl.DeleteBuffers(1, &vbo_);
        vbo_ = 0;
    }
    if (vao_ != 0) {
        gl.DeleteVertexArrays(1, &vao_);
        vao_ = 0;
    }
    indexCount_ = 0;
}

void GpuMesh::draw(const GlApi& gl) const {
    if (vao_ == 0 || indexCount_ == 0) {
        return;
    }
    gl.BindVertexArray(vao_);
    const gl::Enum mode = topology_ == PrimitiveTopology::Lines ? gl::kLines : gl::kTriangles;
    gl.DrawElements(mode, static_cast<gl::Sizei>(indexCount_), gl::kUnsignedInt, nullptr);
    gl.BindVertexArray(0);
}

}  // namespace burhan
