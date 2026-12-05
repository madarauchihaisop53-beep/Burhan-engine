// Reflection / runtime type registry tests: registration, lookup,
// inheritance, properties, methods, conflicts, modules, lifetime.
// See docs/CORE_ARCHITECTURE.md §10-§11.

#include <string>
#include <vector>

#include "core/reflect.hpp"
#include "test_framework.hpp"

using namespace burhan;

namespace {

struct Vec3Holder {
    glm::vec3 position{0.0f};
    float speed = 1.0f;
    int count = 0;
    bool enabled = true;
    std::string name;
};

struct BaseComponent {
    int id = 0;
    std::string label;
};

struct DerivedComponent : BaseComponent {
    float weight = 0.0f;
};

struct GrandchildComponent : DerivedComponent {
    bool active = false;
};

}  // namespace

TEST(reflect_type_registration_and_lookup) {
    TypeRegistry registry;
    Result<TypeId> id = registry.registerType<Vec3Holder>("Vec3Holder", "test", "test");
    EXPECT_TRUE(id.ok());
    EXPECT_TRUE(id.value() != kInvalidTypeId);
    const TypeInfo* byId = registry.findById(id.value());
    EXPECT_TRUE(byId != nullptr);
    EXPECT_STREQ("Vec3Holder", byId->name);
    EXPECT_EQ(sizeof(Vec3Holder), byId->size);
    const TypeInfo* byName = registry.findByName("Vec3Holder");
    EXPECT_TRUE(byName != nullptr);
    EXPECT_EQ(id.value(), byName->id);
    const TypeInfo* byCpp = registry.findByCppType<Vec3Holder>();
    EXPECT_TRUE(byCpp != nullptr);
    EXPECT_EQ(id.value(), byCpp->id);
    EXPECT_EQ(static_cast<size_t>(1), registry.typeCount());
    EXPECT_TRUE(registry.findByName("NoSuchType") == nullptr);
    EXPECT_TRUE(registry.findById(kInvalidTypeId) == nullptr);
    EXPECT_TRUE(registry.findByCppType<BaseComponent>() == nullptr);
}

TEST(reflect_duplicate_registration_is_rejected) {
    TypeRegistry registry;
    CollectingErrorHandler collector;
    ErrorReporter reporter;
    reporter.setHandler(&collector);
    registry.setErrorReporter(&reporter);

    EXPECT_TRUE(registry.registerType<Vec3Holder>("Vec3Holder").ok());
    Result<TypeId> sameName = registry.registerType<BaseComponent>("Vec3Holder");
    EXPECT_FALSE(sameName.ok());
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::AlreadyExists), static_cast<int32_t>(sameName.error().code));

    Result<TypeId> sameCpp = registry.registerType<Vec3Holder>("OtherName");
    EXPECT_FALSE(sameCpp.ok());
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::AlreadyExists), static_cast<int32_t>(sameCpp.error().code));
    EXPECT_EQ(static_cast<size_t>(2), collector.count());
    EXPECT_EQ(static_cast<size_t>(1), registry.typeCount());
}

TEST(reflect_invalid_metadata_is_rejected) {
    TypeRegistry registry;
    TypeInfo empty;
    Result<TypeId> emptyName = registry.registerType(empty);
    EXPECT_FALSE(emptyName.ok());
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::InvalidArgument), static_cast<int32_t>(emptyName.error().code));

    // Duplicate property names are a validation error, not a silent overwrite.
    TypeInfo duplicate;
    duplicate.name = "DuplicateProps";
    PropertyInfo first;
    first.name = "speed";
    PropertyInfo second;
    second.name = "speed";
    duplicate.properties.push_back(first);
    duplicate.properties.push_back(second);
    Result<TypeId> dup = registry.registerType(duplicate);
    EXPECT_FALSE(dup.ok());
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::ValidationError), static_cast<int32_t>(dup.error().code));
    EXPECT_EQ(static_cast<size_t>(0), registry.typeCount());
}

TEST(reflect_base_type_relationships_are_transitive) {
    TypeRegistry registry;
    TypeBuilder<BaseComponent> baseBuilder(registry, "BaseComponent");
    Result<TypeId> baseId = baseBuilder.property("id", &BaseComponent::id).build();
    EXPECT_TRUE(baseId.ok());

    TypeBuilder<DerivedComponent> derivedBuilder(registry, "DerivedComponent");
    Result<TypeId> derivedId = derivedBuilder.base<BaseComponent>()
                                   .property("weight", &DerivedComponent::weight)
                                   .build();
    EXPECT_TRUE(derivedId.ok());

    TypeBuilder<GrandchildComponent> grandchildBuilder(registry, "GrandchildComponent");
    Result<TypeId> grandchildId = grandchildBuilder.base<DerivedComponent>()
                                      .property("active", &GrandchildComponent::active)
                                      .build();
    EXPECT_TRUE(grandchildId.ok());

    EXPECT_TRUE(registry.isDerivedFrom(derivedId.value(), baseId.value()));
    EXPECT_TRUE(registry.isDerivedFrom(grandchildId.value(), baseId.value()));
    EXPECT_TRUE(registry.isDerivedFrom(grandchildId.value(), derivedId.value()));
    EXPECT_TRUE(registry.isDerivedFrom(baseId.value(), baseId.value()));
    EXPECT_FALSE(registry.isDerivedFrom(baseId.value(), derivedId.value()));
    EXPECT_TRUE(registry.isDerivedFrom("GrandchildComponent", "BaseComponent"));
    EXPECT_FALSE(registry.isDerivedFrom("BaseComponent", "GrandchildComponent"));
    EXPECT_FALSE(registry.isDerivedFrom("NoSuchType", "BaseComponent"));

    // A base that is not registered fails the build instead of being dropped.
    TypeRegistry other;
    TypeBuilder<DerivedComponent> orphanBuilder(other, "DerivedComponent");
    Result<TypeId> orphan = orphanBuilder.base<BaseComponent>().build();
    EXPECT_FALSE(orphan.ok());
    EXPECT_EQ(static_cast<int32_t>(ErrorCode::DependencyError), static_cast<int32_t>(orphan.error().code));
}

TEST(reflect_property_metadata_and_access) {
    TypeRegistry registry;
    TypeBuilder<Vec3Holder> builder(registry, "Vec3Holder");
    Result<TypeId> id = builder.category("test")
                            .module("test")
                            .description("holder for reflection tests")
                            .property("position", &Vec3Holder::position)
                            .property("speed", &Vec3Holder::speed)
                            .property("count", &Vec3Holder::count)
                            .property("enabled", &Vec3Holder::enabled)
                            .property("name", &Vec3Holder::name)
                            .propertyMetadata("speed", "min", "0")
                            .propertyMetadata("speed", "max", "100")
                            .build();
    EXPECT_TRUE(id.ok());
    const TypeInfo* info = registry.findById(id.value());
    EXPECT_TRUE(info != nullptr);
    EXPECT_EQ(static_cast<size_t>(5), info->properties.size());
    EXPECT_STREQ("test", info->category);
    EXPECT_STREQ("test", info->module);

    const PropertyInfo* speed = info->findProperty("speed");
    EXPECT_TRUE(speed != nullptr);
    EXPECT_EQ(static_cast<int32_t>(PropertyType::Float), static_cast<int32_t>(speed->type));
    EXPECT_STREQ("float", speed->typeName);
    EXPECT_EQ(sizeof(float), speed->size);
    EXPECT_STREQ("0", speed->metadataValue("min"));
    EXPECT_STREQ("100", speed->metadataValue("max"));
    EXPECT_STREQ("", speed->metadataValue("missing"));
    EXPECT_TRUE(info->findProperty("nope") == nullptr);

    // Getter/setter round trip through Value.
    Vec3Holder holder;
    holder.speed = 3.5f;
    holder.position = glm::vec3(1.0f, 2.0f, 3.0f);
    holder.count = 7;
    holder.enabled = true;
    holder.name = "hero";
    Value speedValue = speed->getter(&holder);
    EXPECT_TRUE(speedValue.isFloat());
    EXPECT_NEAR(3.5, speedValue.asFloat(), 1e-6);

    Value newSpeed;
    newSpeed.data = 9.25;
    EXPECT_TRUE(speed->setter(&holder, newSpeed).ok);
    EXPECT_NEAR(9.25, holder.speed, 1e-6);

    const PropertyInfo* position = info->findProperty("position");
    Value positionValue = position->getter(&holder);
    EXPECT_TRUE(positionValue.isVec3());
    EXPECT_NEAR(1.0, positionValue.asVec3()[0], 1e-6);

    const PropertyInfo* name = info->findProperty("name");
    Value nameValue = name->getter(&holder);
    EXPECT_TRUE(nameValue.isString());
    EXPECT_STREQ("hero", nameValue.asString());

    // Wrong-kind assignment fails instead of corrupting the field.
    Value wrong;
    wrong.data = std::string("not a float");
    EXPECT_FALSE(speed->setter(&holder, wrong).ok);
    EXPECT_NEAR(9.25, holder.speed, 1e-6);
    // Null object fails instead of crashing.
    EXPECT_FALSE(speed->setter(nullptr, newSpeed).ok);
    EXPECT_TRUE(speed->getter(nullptr).isEmpty());
}

TEST(reflect_safe_type_queries_never_crash) {
    TypeRegistry registry;
    EXPECT_TRUE(registry.registerType<Vec3Holder>("Vec3Holder").ok());
    const TypeInfo* info = registry.findByName("Vec3Holder");
    EXPECT_TRUE(info != nullptr);
    EXPECT_TRUE(info->findProperty("missing") == nullptr);
    EXPECT_TRUE(info->findMethod("missing") == nullptr);
    EXPECT_FALSE(info->hasMetadata("missing"));
    EXPECT_STREQ("fallback", info->metadataValue("missing", "fallback"));
    EXPECT_FALSE(registry.isDerivedFrom(kInvalidTypeId, kInvalidTypeId));
    EXPECT_FALSE(registry.isDerivedFrom(9999, 8888));
}

TEST(reflect_method_metadata_and_invocation) {
    struct Counter {
        int value = 0;
        void add(int delta) { value += delta; }
    };
    TypeRegistry registry;
    TypeBuilder<Counter> builder(registry, "Counter");
    MethodInfo add;
    add.name = "add";
    add.signature = "add(int)";
    add.description = "adds delta to value";
    add.invoker = [](void* object, const std::vector<Value>& args) -> Value {
        auto* counter = static_cast<Counter*>(object);
        if (counter == nullptr || args.size() != 1 || !args[0].isInt()) {
            return Value{};
        }
        counter->add(static_cast<int>(args[0].asInt()));
        Value result;
        result.data = static_cast<int64_t>(counter->value);
        return result;
    };
    Result<TypeId> id = builder.property("value", &Counter::value).method(add).build();
    EXPECT_TRUE(id.ok());
    const TypeInfo* info = registry.findById(id.value());
    EXPECT_TRUE(info != nullptr);
    const MethodInfo* found = info->findMethod("add");
    EXPECT_TRUE(found != nullptr);
    EXPECT_STREQ("add(int)", found->signature);

    Counter counter;
    Value delta;
    delta.data = static_cast<int64_t>(5);
    Value result = found->invoker(&counter, {delta});
    EXPECT_TRUE(result.isInt());
    EXPECT_EQ(static_cast<int64_t>(5), result.asInt());
    EXPECT_EQ(5, counter.value);
}

TEST(reflect_registration_conflicts_are_reported) {
    TypeRegistry registry;
    CollectingErrorHandler collector;
    ErrorReporter reporter;
    reporter.setHandler(&collector);
    registry.setErrorReporter(&reporter);

    EXPECT_TRUE(registry.registerType<Vec3Holder>("Vec3Holder").ok());
    // Conflicting re-registration reports through the reporter.
    Result<TypeId> conflict = registry.registerType<BaseComponent>("Vec3Holder");
    EXPECT_FALSE(conflict.ok());
    EXPECT_EQ(static_cast<size_t>(1), collector.count());
    EXPECT_EQ(static_cast<int32_t>(ErrorCategory::Reflection),
              static_cast<int32_t>(collector.errors()[0].category));
    // The original registration is untouched.
    EXPECT_TRUE(registry.findByName("Vec3Holder") != nullptr);
    EXPECT_EQ(static_cast<size_t>(1), registry.typeCount());
}

TEST(reflect_multiple_module_registrations) {
    TypeRegistry registry;
    Result<void> sceneModule = registry.registerModule("scene", [](TypeRegistry& reg) {
        TypeBuilder<Vec3Holder> builder(reg, "Vec3Holder");
        return builder.module("scene").category("scene").build().andThen([](TypeId) {
            return Result<void>::success();
        });
    });
    EXPECT_TRUE(sceneModule.ok());
    Result<void> physicsModule = registry.registerModule("physics", [](TypeRegistry& reg) {
        TypeBuilder<BaseComponent> builder(reg, "BaseComponent");
        return builder.module("physics").category("physics").build().andThen([](TypeId) {
            return Result<void>::success();
        });
    });
    EXPECT_TRUE(physicsModule.ok());
    EXPECT_EQ(static_cast<size_t>(2), registry.typeCount());
    EXPECT_EQ(static_cast<size_t>(1), registry.typesInModule("scene").size());
    EXPECT_EQ(static_cast<size_t>(1), registry.typesInModule("physics").size());
    EXPECT_EQ(static_cast<size_t>(0), registry.typesInModule("audio").size());
    EXPECT_STREQ("scene", registry.findByName("Vec3Holder")->module);
    EXPECT_STREQ("physics", registry.findByName("BaseComponent")->module);

    Result<void> emptyModule = registry.registerModule("", [](TypeRegistry&) {
        return Result<void>::success();
    });
    EXPECT_FALSE(emptyModule.ok());
}

TEST(reflect_unregister_respects_dependents) {
    TypeRegistry registry;
    TypeBuilder<BaseComponent> baseBuilder(registry, "BaseComponent");
    Result<TypeId> baseId = baseBuilder.build();
    EXPECT_TRUE(baseId.ok());
    TypeBuilder<DerivedComponent> derivedBuilder(registry, "DerivedComponent");
    Result<TypeId> derivedId = derivedBuilder.base<BaseComponent>().build();
    EXPECT_TRUE(derivedId.ok());

    // Base cannot go while a derived type still lists it.
    EXPECT_FALSE(registry.unregisterType(baseId.value()));
    EXPECT_TRUE(registry.unregisterType(derivedId.value()));
    EXPECT_TRUE(registry.unregisterType(baseId.value()));
    EXPECT_EQ(static_cast<size_t>(0), registry.typeCount());
    EXPECT_TRUE(registry.findByName("BaseComponent") == nullptr);
    EXPECT_FALSE(registry.unregisterType(baseId.value()));
}

TEST(reflect_clear_and_diagnostics) {
    TypeRegistry registry;
    EXPECT_TRUE(registry.registerType<Vec3Holder>("Vec3Holder").ok());
    EXPECT_TRUE(registry.registerType<BaseComponent>("BaseComponent").ok());
    EXPECT_TRUE(registry.diagnostics().find("types=2") != std::string::npos);
    registry.clear();
    EXPECT_EQ(static_cast<size_t>(0), registry.typeCount());
    EXPECT_TRUE(registry.findByName("Vec3Holder") == nullptr);
    // Re-registration after clear works (fresh ids, no stale mappings).
    EXPECT_TRUE(registry.registerType<Vec3Holder>("Vec3Holder").ok());
    EXPECT_EQ(static_cast<size_t>(1), registry.typeCount());
}

TEST(reflect_global_registry_is_a_singleton) {
    TypeRegistry& first = TypeRegistry::global();
    TypeRegistry& second = TypeRegistry::global();
    EXPECT_TRUE(&first == &second);
    first.clear();
    EXPECT_TRUE(first.registerType<Vec3Holder>("GlobalVec3Holder").ok());
    EXPECT_TRUE(second.findByName("GlobalVec3Holder") != nullptr);
    first.clear();  // leave the global clean for other tests
    EXPECT_EQ(static_cast<size_t>(0), first.typeCount());
}

TEST(reflect_value_helpers) {
    Value empty;
    EXPECT_TRUE(empty.isEmpty());
    EXPECT_STREQ("empty", empty.typeName());
    Value number;
    number.data = 3.25;
    EXPECT_TRUE(number.isFloat());
    EXPECT_STREQ("float", number.typeName());
    EXPECT_TRUE(number.toString().find("3.25") != std::string::npos);
    Value flag;
    flag.data = true;
    EXPECT_STREQ("true", flag.toString());
    Value text;
    text.data = std::string("hello");
    EXPECT_STREQ("hello", text.toString());
    Value vec;
    vec.data = Vec3Value{1.0, 2.0, 3.0};
    EXPECT_TRUE(vec.isVec3());
    EXPECT_STREQ("vec3", vec.typeName());
}
