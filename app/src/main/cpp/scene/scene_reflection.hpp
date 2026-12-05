// Explicit reflection registration for Scene, Math, and Material engine types.
//
// Keeps scene/entity.{hpp,cpp} and scene/serializer.{hpp,cpp} untouched while
// exposing full runtime reflection, constraints, attributes, and schema metadata
// for editor inspectors, serialization, and AI tools.
#pragma once

#include "core/reflect.hpp"
#include "core/result.hpp"
#include "math/math.hpp"
#include "rendering/material.hpp"
#include "scene/entity.hpp"
#include "scene/scene.hpp"

namespace burhan::scene {

// Registers Transform, enums (LightType, BodyType, ColliderShape, TextureRole),
// components, PbrMaterial, and SceneEnvironment under module "scene".
// Requires module "core" primitives to be registered first (auto-ensures core).
Status registerSceneReflectionTypes(reflect::TypeRegistry& registry);

}  // namespace burhan::scene

BURHAN_REFLECT_TYPE(burhan::Transform, "burhan::Transform");
BURHAN_REFLECT_TYPE(burhan::LightType, "burhan::LightType");
BURHAN_REFLECT_TYPE(burhan::BodyType, "burhan::BodyType");
BURHAN_REFLECT_TYPE(burhan::ColliderShape, "burhan::ColliderShape");
BURHAN_REFLECT_TYPE(burhan::TextureRole, "burhan::TextureRole");
BURHAN_REFLECT_TYPE(burhan::PbrMaterial, "burhan::PbrMaterial");
BURHAN_REFLECT_TYPE(burhan::MeshRendererComponent, "burhan::MeshRendererComponent");
BURHAN_REFLECT_TYPE(burhan::CameraComponent, "burhan::CameraComponent");
BURHAN_REFLECT_TYPE(burhan::LightComponent, "burhan::LightComponent");
BURHAN_REFLECT_TYPE(burhan::RigidBodyComponent, "burhan::RigidBodyComponent");
BURHAN_REFLECT_TYPE(burhan::ScriptComponent, "burhan::ScriptComponent");
BURHAN_REFLECT_TYPE(burhan::AudioSourceComponent, "burhan::AudioSourceComponent");
BURHAN_REFLECT_TYPE(burhan::SceneEnvironment, "burhan::SceneEnvironment");
