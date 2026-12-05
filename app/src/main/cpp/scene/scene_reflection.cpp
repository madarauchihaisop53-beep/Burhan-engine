#include "scene/scene_reflection.hpp"

#include "core/log.hpp"

namespace burhan::scene {
namespace {

constexpr const char* kTag = "SceneReflect";

reflect::PropertyConstraints range(double minVal, double maxVal, double step = 0.0) {
    reflect::PropertyConstraints c;
    c.hasMin = true;
    c.minValue = minVal;
    c.hasMax = true;
    c.maxValue = maxVal;
    c.step = step;
    return c;
}

reflect::PropertyFlags editorAndAiFlags() {
    return reflect::PropertyFlags::Serializable | reflect::PropertyFlags::EditorVisible |
           reflect::PropertyFlags::AiInspectable;
}

template <typename T>
Status registerIfMissing(reflect::TypeRegistry& registry, reflect::TypeInfo info) {
    if (registry.hasType(reflect::typeIdOf<T>())) {
        return Status::success();
    }
    return registry.registerType(std::move(info)).status();
}

}  // namespace

Status registerSceneReflectionTypes(reflect::TypeRegistry& registry) {
    // Explicit dependency order: core primitives and math value types first.
    Status s = reflect::registerCoreReflectionTypes(registry);
    if (!s) return s;

    const auto registerBody = [](reflect::TypeRegistry& reg) -> Status {
        Status st = Status::success();

        // Enums
        st = registerIfMissing<LightType>(
            reg,
            reflect::TypeBuilder<LightType>()
                .displayName("Light Type")
                .category("Scene/Enum")
                .module("scene")
                .description("Light emission mode.")
                .enumValue("Directional", LightType::Directional, "Directional", "Infinite sun light")
                .enumValue("Point", LightType::Point, "Point", "Omnidirectional local light")
                .enumValue("Spot", LightType::Spot, "Spot", "Cone-attenuated spotlight")
                .build());
        if (!st) return st;

        st = registerIfMissing<BodyType>(
            reg,
            reflect::TypeBuilder<BodyType>()
                .displayName("RigidBody Type")
                .category("Physics/Enum")
                .module("scene")
                .enumValue("StaticBody", BodyType::StaticBody, "Static")
                .enumValue("DynamicBody", BodyType::DynamicBody, "Dynamic")
                .enumValue("KinematicBody", BodyType::KinematicBody, "Kinematic")
                .build());
        if (!st) return st;

        st = registerIfMissing<ColliderShape>(
            reg,
            reflect::TypeBuilder<ColliderShape>()
                .displayName("Collider Shape")
                .category("Physics/Enum")
                .module("scene")
                .enumValue("Box", ColliderShape::Box, "Box")
                .enumValue("Sphere", ColliderShape::Sphere, "Sphere")
                .build());
        if (!st) return st;

        st = registerIfMissing<TextureRole>(
            reg,
            reflect::TypeBuilder<TextureRole>()
                .displayName("Texture Role")
                .category("Rendering/Enum")
                .module("scene")
                .enumValue("Unknown", TextureRole::Unknown)
                .enumValue("BaseColor", TextureRole::BaseColor)
                .enumValue("Normal", TextureRole::Normal)
                .enumValue("MetallicRoughness", TextureRole::MetallicRoughness)
                .enumValue("Emissive", TextureRole::Emissive)
                .build());
        if (!st) return st;

        // Transform
        {
            reflect::MethodInfo setEulerMethod;
            setEulerMethod.name = "setEulerDegrees";
            setEulerMethod.displayName = "Set Euler Degrees";
            setEulerMethod.description = "Sets rotation from XYZ intrinsic Euler degrees.";
            setEulerMethod.returnType = reflect::kInvalidTypeId;
            setEulerMethod.parameters = {
                {"degrees", reflect::typeIdOf<glm::vec3>(), "XYZ angles in degrees", false, {}}};
            setEulerMethod.invoke = [](reflect::ReflectedRef ref,
                                       std::span<const reflect::PropertyValue> args)
                -> Expected<reflect::PropertyValue> {
                auto* t = static_cast<Transform*>(ref.data);
                if (t == nullptr || args.empty()) {
                    return Expected<reflect::PropertyValue>::failure("expected vec3 argument");
                }
                auto deg = args[0].asVec3();
                if (!deg) return deg.status();
                t->setEulerDegrees(*deg);
                return reflect::PropertyValue{};
            };

            st = registerIfMissing<Transform>(
                reg,
                reflect::TypeBuilder<Transform>()
                    .displayName("Transform")
                    .category("Scene/Core")
                    .module("scene")
                    .kind(reflect::TypeKind::Struct)
                    .description("Position, quaternion rotation, and local scale.")
                    .property("position", &Transform::position,
                              {"Position", "Transform", "Local-space translation", editorAndAiFlags(), {}, {}})
                    .property("rotation", &Transform::rotation,
                              {"Rotation", "Transform", "Local-space orientation quaternion", editorAndAiFlags(), {}, {}})
                    .property("scale", &Transform::scale,
                              {"Scale", "Transform", "Local-space scale", editorAndAiFlags(), {}, {}})
                    .method(std::move(setEulerMethod))
                    .build());
            if (!st) return st;
        }

        // PbrMaterial
        {
            reflect::MethodInfo normalizeMethod;
            normalizeMethod.name = "normalize";
            normalizeMethod.displayName = "Normalize";
            normalizeMethod.description = "Clamps material parameters to physically valid ranges.";
            normalizeMethod.invoke = [](reflect::ReflectedRef ref,
                                        std::span<const reflect::PropertyValue>)
                -> Expected<reflect::PropertyValue> {
                auto* mat = static_cast<PbrMaterial*>(ref.data);
                if (mat == nullptr) {
                    return Expected<reflect::PropertyValue>::failure("null PbrMaterial");
                }
                mat->normalize();
                return reflect::PropertyValue{};
            };

            st = registerIfMissing<PbrMaterial>(
                reg,
                reflect::TypeBuilder<PbrMaterial>()
                    .displayName("PBR Material")
                    .category("Rendering")
                    .module("scene")
                    .kind(reflect::TypeKind::Struct)
                    .description("Metallic/roughness physically based surface material.")
                    .property("name", &PbrMaterial::name,
                              {"Name", "Identity", "Material display name", editorAndAiFlags(), {}, {}})
                    .property("baseColor", &PbrMaterial::baseColor,
                              {"Base Color", "Surface", "Linear RGB albedo", editorAndAiFlags(),
                               range(0.0, 1.0, 0.01), {{"uiWidget", "color"}}})
                    .property("metallic", &PbrMaterial::metallic,
                              {"Metallic", "Surface", "Metalness factor [0..1]", editorAndAiFlags(),
                               range(0.0, 1.0, 0.01), {}})
                    .property("roughness", &PbrMaterial::roughness,
                              {"Roughness", "Surface", "Microfacet roughness [0..1]", editorAndAiFlags(),
                               range(0.0, 1.0, 0.01), {}})
                    .property("emissive", &PbrMaterial::emissive,
                              {"Emissive Color", "Emission", "Emissive RGB tint", editorAndAiFlags(),
                               range(0.0, 1.0, 0.01), {{"uiWidget", "color"}}})
                    .property("emissiveStrength", &PbrMaterial::emissiveStrength,
                              {"Emissive Strength", "Emission", "Emissive intensity multiplier",
                               editorAndAiFlags(), range(0.0, 100.0, 0.1), {}})
                    .property("opacity", &PbrMaterial::opacity,
                              {"Opacity", "Surface", "Alpha opacity [0..1]", editorAndAiFlags(),
                               range(0.0, 1.0, 0.01), {}})
                    .property("doubleSided", &PbrMaterial::doubleSided,
                              {"Double Sided", "Surface", "Disable backface culling", editorAndAiFlags(), {}, {}})
                    .property("baseColorTexture", &PbrMaterial::baseColorTexture,
                              {"Base Color Texture", "Textures", "Albedo texture AssetId",
                               editorAndAiFlags(), {}, {{"assetType", "texture"}}})
                    .property("normalTexture", &PbrMaterial::normalTexture,
                              {"Normal Texture", "Textures", "Tangent-space normal AssetId",
                               editorAndAiFlags(), {}, {{"assetType", "texture"}}})
                    .property("metallicRoughnessTexture", &PbrMaterial::metallicRoughnessTexture,
                              {"Metallic-Roughness Texture", "Textures", "Packed G=roughness B=metal AssetId",
                               editorAndAiFlags(), {}, {{"assetType", "texture"}}})
                    .property("emissiveTexture", &PbrMaterial::emissiveTexture,
                              {"Emissive Texture", "Textures", "Emissive texture AssetId",
                               editorAndAiFlags(), {}, {{"assetType", "texture"}}})
                    .method(std::move(normalizeMethod))
                    .jsonSerializer(
                        [](reflect::ConstReflectedRef ref) -> Expected<Json> {
                            return static_cast<const PbrMaterial*>(ref.data)->toJson();
                        },
                        [](reflect::ReflectedRef ref, const Json& j) -> Status {
                            *static_cast<PbrMaterial*>(ref.data) = PbrMaterial::fromJson(j);
                            return Status::success();
                        })
                    .build());
            if (!st) return st;
        }

        // MeshRendererComponent
        st = registerIfMissing<MeshRendererComponent>(
            reg,
            reflect::TypeBuilder<MeshRendererComponent>()
                .displayName("Mesh Renderer")
                .category("Scene/Component")
                .module("scene")
                .kind(reflect::TypeKind::Component)
                .property("meshAsset", &MeshRendererComponent::meshAsset,
                          {"Mesh Asset", "Mesh", "Mesh asset identifier", editorAndAiFlags(), {},
                           {{"assetType", "mesh"}}})
                .property("materialAsset", &MeshRendererComponent::materialAsset,
                          {"Material Asset", "Mesh", "Material asset identifier", editorAndAiFlags(), {},
                           {{"assetType", "material"}}})
                .property("castShadow", &MeshRendererComponent::castShadow,
                          {"Cast Shadow", "Rendering", "Include entity in directional shadow maps",
                           editorAndAiFlags(), {}, {}})
                .property("visible", &MeshRendererComponent::visible,
                          {"Visible", "Rendering", "Draw entity in main render pass",
                           editorAndAiFlags(), {}, {}})
                .build());
        if (!st) return st;

        // CameraComponent
        st = registerIfMissing<CameraComponent>(
            reg,
            reflect::TypeBuilder<CameraComponent>()
                .displayName("Camera")
                .category("Scene/Component")
                .module("scene")
                .kind(reflect::TypeKind::Component)
                .property("fovYDegrees", &CameraComponent::fovYDegrees,
                          {"Vertical FOV", "Projection", "Field of view in degrees",
                           editorAndAiFlags(), range(10.0, 140.0, 1.0), {{"unit", "deg"}}})
                .property("nearZ", &CameraComponent::nearZ,
                          {"Near Plane", "Projection", "Near clipping distance",
                           editorAndAiFlags(), range(0.001, 100.0, 0.01), {{"unit", "m"}}})
                .property("farZ", &CameraComponent::farZ,
                          {"Far Plane", "Projection", "Far clipping distance",
                           editorAndAiFlags(), range(1.0, 100000.0, 1.0), {{"unit", "m"}}})
                .property("primary", &CameraComponent::primary,
                          {"Primary Camera", "Camera", "Use as active gameplay camera",
                           editorAndAiFlags(), {}, {}})
                .build());
        if (!st) return st;

        // LightComponent
        st = registerIfMissing<LightComponent>(
            reg,
            reflect::TypeBuilder<LightComponent>()
                .displayName("Light")
                .category("Scene/Component")
                .module("scene")
                .kind(reflect::TypeKind::Component)
                .property("type", &LightComponent::type,
                          {"Light Type", "Light", "Directional, Point, or Spot",
                           editorAndAiFlags(), {}, {}})
                .property("color", &LightComponent::color,
                          {"Color", "Light", "Linear RGB light color",
                           editorAndAiFlags(), range(0.0, 1.0, 0.01), {{"uiWidget", "color"}}})
                .property("intensity", &LightComponent::intensity,
                          {"Intensity", "Light", "Luminous intensity",
                           editorAndAiFlags(), range(0.0, 100000.0, 0.1), {}})
                .property("range", &LightComponent::range,
                          {"Range", "Light", "Maximum attenuation radius",
                           editorAndAiFlags(), range(0.01, 10000.0, 0.5), {{"unit", "m"}}})
                .property("spotAngleDegrees", &LightComponent::spotAngleDegrees,
                          {"Spot Angle", "Light", "Outer spotlight cone angle in degrees",
                           editorAndAiFlags(), range(1.0, 179.0, 1.0), {{"unit", "deg"}}})
                .property("castShadow", &LightComponent::castShadow,
                          {"Cast Shadow", "Light", "Enable shadow casting for directional light",
                           editorAndAiFlags(), {}, {}})
                .build());
        if (!st) return st;

        // RigidBodyComponent
        st = registerIfMissing<RigidBodyComponent>(
            reg,
            reflect::TypeBuilder<RigidBodyComponent>()
                .displayName("Rigid Body")
                .category("Scene/Component")
                .module("scene")
                .kind(reflect::TypeKind::Component)
                .property("bodyType", &RigidBodyComponent::bodyType,
                          {"Body Type", "Physics", "Static, Dynamic, or Kinematic",
                           editorAndAiFlags(), {}, {}})
                .property("shape", &RigidBodyComponent::shape,
                          {"Collider Shape", "Physics", "Box or Sphere collider",
                           editorAndAiFlags(), {}, {}})
                .property("mass", &RigidBodyComponent::mass,
                          {"Mass", "Physics", "Body mass in kg",
                           editorAndAiFlags(), range(0.001, 100000.0, 0.1), {{"unit", "kg"}}})
                .property("friction", &RigidBodyComponent::friction,
                          {"Friction", "Physics", "Surface friction coefficient",
                           editorAndAiFlags(), range(0.0, 2.0, 0.05), {}})
                .property("restitution", &RigidBodyComponent::restitution,
                          {"Restitution", "Physics", "Bounciness [0..1]",
                           editorAndAiFlags(), range(0.0, 1.0, 0.05), {}})
                .property("halfExtents", &RigidBodyComponent::halfExtents,
                          {"Half Extents", "Collider", "Box half extents",
                           editorAndAiFlags(), range(0.001, 10000.0, 0.05), {}})
                .property("radius", &RigidBodyComponent::radius,
                          {"Radius", "Collider", "Sphere collider radius",
                           editorAndAiFlags(), range(0.001, 10000.0, 0.05), {{"unit", "m"}}})
                .property("useGravity", &RigidBodyComponent::useGravity,
                          {"Use Gravity", "Physics", "Apply world gravity",
                           editorAndAiFlags(), {}, {}})
                .property("layer", &RigidBodyComponent::layer,
                          {"Collision Layer", "Physics", "Collision layer bitmask",
                           editorAndAiFlags(), {}, {}})
                .property("layerMask", &RigidBodyComponent::layerMask,
                          {"Collision Mask", "Physics", "Colliding layer mask",
                           editorAndAiFlags(), {}, {}})
                .build());
        if (!st) return st;

        // ScriptComponent
        st = registerIfMissing<ScriptComponent>(
            reg,
            reflect::TypeBuilder<ScriptComponent>()
                .displayName("Lua Script")
                .category("Scene/Component")
                .module("scene")
                .kind(reflect::TypeKind::Component)
                .property("scriptPath", &ScriptComponent::scriptPath,
                          {"Script Path", "Scripting", "Relative path under scripts/",
                           editorAndAiFlags(), {}, {{"assetType", "script"}}})
                .property("enabled", &ScriptComponent::enabled,
                          {"Enabled", "Scripting", "Run script lifecycle hooks",
                           editorAndAiFlags(), {}, {}})
                .property("started", &ScriptComponent::started,
                          {"Started", "Runtime", "Whether on_start() has executed",
                           reflect::PropertyFlags::ReadOnly | reflect::PropertyFlags::Transient, {}, {}})
                .build());
        if (!st) return st;

        // AudioSourceComponent
        st = registerIfMissing<AudioSourceComponent>(
            reg,
            reflect::TypeBuilder<AudioSourceComponent>()
                .displayName("Audio Source")
                .category("Scene/Component")
                .module("scene")
                .kind(reflect::TypeKind::Component)
                .property("clipAsset", &AudioSourceComponent::clipAsset,
                          {"Audio Clip", "Audio", "Clip asset identifier",
                           editorAndAiFlags(), {}, {{"assetType", "audio"}}})
                .property("volume", &AudioSourceComponent::volume,
                          {"Volume", "Audio", "Linear gain [0..1]",
                           editorAndAiFlags(), range(0.0, 1.0, 0.05), {}})
                .property("pitch", &AudioSourceComponent::pitch,
                          {"Pitch", "Audio", "Playback pitch multiplier",
                           editorAndAiFlags(), range(0.25, 4.0, 0.05), {}})
                .property("loop", &AudioSourceComponent::loop,
                          {"Loop", "Audio", "Loop playback continuously",
                           editorAndAiFlags(), {}, {}})
                .property("playOnAwake", &AudioSourceComponent::playOnAwake,
                          {"Play On Awake", "Audio", "Start playback when play mode begins",
                           editorAndAiFlags(), {}, {}})
                .property("spatial", &AudioSourceComponent::spatial,
                          {"Spatial 3D", "Audio", "Apply 3D distance attenuation",
                           editorAndAiFlags(), {}, {}})
                .property("minDistance", &AudioSourceComponent::minDistance,
                          {"Min Distance", "Audio", "Distance where attenuation begins",
                           editorAndAiFlags(), range(0.01, 1000.0, 0.5), {{"unit", "m"}}})
                .property("maxDistance", &AudioSourceComponent::maxDistance,
                          {"Max Distance", "Audio", "Maximum audible distance",
                           editorAndAiFlags(), range(0.01, 10000.0, 1.0), {{"unit", "m"}}})
                .build());
        if (!st) return st;

        // SceneEnvironment
        st = registerIfMissing<SceneEnvironment>(
            reg,
            reflect::TypeBuilder<SceneEnvironment>()
                .displayName("Scene Environment")
                .category("Scene/Core")
                .module("scene")
                .kind(reflect::TypeKind::Struct)
                .property("skyTop", &SceneEnvironment::skyTop,
                          {"Sky Top", "Sky", "Zenith sky color", editorAndAiFlags(),
                           range(0.0, 1.0, 0.01), {{"uiWidget", "color"}}})
                .property("skyHorizon", &SceneEnvironment::skyHorizon,
                          {"Sky Horizon", "Sky", "Horizon sky color", editorAndAiFlags(),
                           range(0.0, 1.0, 0.01), {{"uiWidget", "color"}}})
                .property("groundColor", &SceneEnvironment::groundColor,
                          {"Ground Color", "Sky", "Lower hemisphere bounce albedo", editorAndAiFlags(),
                           range(0.0, 1.0, 0.01), {{"uiWidget", "color"}}})
                .property("ambientIntensity", &SceneEnvironment::ambientIntensity,
                          {"Ambient Intensity", "Lighting", "Hemisphere ambient multiplier",
                           editorAndAiFlags(), range(0.0, 10.0, 0.05), {}})
                .property("exposure", &SceneEnvironment::exposure,
                          {"Exposure", "Post", "Scene exposure", editorAndAiFlags(),
                           range(0.05, 16.0, 0.05), {}})
                .property("shadowsEnabled", &SceneEnvironment::shadowsEnabled,
                          {"Shadows Enabled", "Shadows", "Enable directional shadows",
                           editorAndAiFlags(), {}, {}})
                .property("shadowMapSize", &SceneEnvironment::shadowMapSize,
                          {"Shadow Map Size", "Shadows", "Shadow map resolution",
                           editorAndAiFlags(), range(256.0, 4096.0), {}})
                .build());
        return st;
    };

    if (registry.isModuleRegistered("scene")) {
        return registerBody(registry);
    }
    const Status modStatus = registry.registerModule("scene", registerBody);
    if (modStatus) {
        BURHAN_DEBUG(kTag, "scene reflection types registered");
    }
    return modStatus;
}

}  // namespace burhan::scene
