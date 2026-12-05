#include <atomic>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "core/reflect.hpp"
#include "scene/scene_reflection.hpp"
#include "test_framework.hpp"

using namespace burhan;
using namespace burhan::reflect;

namespace {

struct TestBase {
    int baseTag = 10;
    float baseWeight = 1.5f;
    virtual ~TestBase() = default;
};

struct TestExtraMixin {
    int mixinCode = 42;
};

struct TestDerived : public TestBase, public TestExtraMixin {
    std::string label = "default";
    int derivedCount = 3;

    int computeSum(int delta) const { return baseTag + derivedCount + delta; }
};

struct InvalidAlignmentDummy {
    int value = 0;
};

}  // namespace

BURHAN_REFLECT_TYPE(TestBase, "burhan::test::TestBase");
BURHAN_REFLECT_TYPE(TestExtraMixin, "burhan::test::TestExtraMixin");
BURHAN_REFLECT_TYPE(TestDerived, "burhan::test::TestDerived");
BURHAN_REFLECT_TYPE(InvalidAlignmentDummy, "burhan::test::InvalidAlignmentDummy");

TEST(reflect_registers_core_primitives_and_supports_lookup) {
    TypeRegistry reg;
    EXPECT_TRUE(registerCoreReflectionTypes(reg).ok);
    EXPECT_TRUE(reg.hasType(typeIdOf<bool>()));
    EXPECT_TRUE(reg.hasType("int32"));
    EXPECT_TRUE(reg.hasType("glm::vec3"));
    EXPECT_TRUE(reg.validateRegistry().ok);

    const auto vec3Info = reg.findType("glm::vec3");
    EXPECT_TRUE(vec3Info != nullptr);
    EXPECT_EQ(typeIdOf<glm::vec3>(), vec3Info->id);
    EXPECT_EQ(static_cast<size_t>(3), vec3Info->properties.size());

    // Unknown types resolve cleanly to null / kInvalidTypeId.
    EXPECT_TRUE(reg.findType("non::existent::Type") == nullptr);
    EXPECT_EQ(kInvalidTypeId, reg.resolveId("non::existent::Type"));
}

TEST(reflect_detects_duplicate_type_registration) {
    TypeRegistry reg;
    EXPECT_TRUE(registerCoreReflectionTypes(reg).ok);

    const auto first = TypeBuilder<TestBase>()
                           .module("mod_a")
                           .property("baseTag", &TestBase::baseTag)
                           .registerInto(reg);
    EXPECT_TRUE(first.ok());

    const auto dup = TypeBuilder<TestBase>()
                         .module("mod_b")
                         .property("baseTag", &TestBase::baseTag)
                         .registerInto(reg);
    EXPECT_FALSE(dup.ok());
    EXPECT_TRUE(dup.error().find("duplicate") != std::string::npos);
    EXPECT_TRUE(dup.error().find("mod_a") != std::string::npos);
}

TEST(reflect_rejects_invalid_type_metadata) {
    TypeRegistry reg;
    EXPECT_TRUE(registerCoreReflectionTypes(reg).ok);

    // Empty name
    {
        TypeInfo bad;
        bad.name = "";
        EXPECT_FALSE(reg.registerType(std::move(bad)).ok());
    }
    // Whitespace-padded name
    {
        TypeInfo bad;
        bad.name = " bad::Name ";
        EXPECT_FALSE(reg.registerType(std::move(bad)).ok());
    }
    // Mismatched explicit TypeId
    {
        TypeInfo bad;
        bad.name = "burhan::test::Mismatched";
        bad.id = 123456789ull;
        EXPECT_FALSE(reg.registerType(std::move(bad)).ok());
    }
    // Non-power-of-two alignment
    {
        TypeInfo bad = TypeBuilder<InvalidAlignmentDummy>().build();
        bad.alignment = 3;
        EXPECT_FALSE(reg.registerType(std::move(bad)).ok());
    }
    // Invalid property constraints (min > max)
    {
        PropertyConstraints badRange;
        badRange.hasMin = true;
        badRange.minValue = 10.0;
        badRange.hasMax = true;
        badRange.maxValue = 2.0;
        const auto res = TypeBuilder<TestBase>()
                             .property("baseWeight", &TestBase::baseWeight,
                                       {"Weight", "", "", PropertyFlags::Serializable, badRange, {}})
                             .registerInto(reg);
        EXPECT_FALSE(res.ok());
    }
    // Duplicate property names
    {
        const auto res = TypeBuilder<TestBase>()
                             .property("baseTag", &TestBase::baseTag)
                             .property("baseTag", &TestBase::baseTag)
                             .registerInto(reg);
        EXPECT_FALSE(res.ok());
    }
    // Non-enum with enumValues
    {
        TypeInfo bad = TypeBuilder<TestBase>().build();
        bad.kind = TypeKind::Struct;
        bad.enumValues.push_back(EnumValueInfo{"One", "One", 1, ""});
        EXPECT_FALSE(reg.registerType(std::move(bad)).ok());
    }
    // Self-inheritance
    {
        TypeInfo bad = TypeBuilder<TestBase>().build();
        bad.baseTypes.push_back(BaseRelation{bad.id, nullptr, nullptr});
        EXPECT_FALSE(reg.registerType(std::move(bad)).ok());
    }
}

TEST(reflect_supports_inheritance_safe_casts_and_cycle_detection) {
    TypeRegistry reg;
    EXPECT_TRUE(registerCoreReflectionTypes(reg).ok);

    EXPECT_TRUE(TypeBuilder<TestBase>()
                    .property("baseTag", &TestBase::baseTag)
                    .property("baseWeight", &TestBase::baseWeight)
                    .registerInto(reg)
                    .ok());

    EXPECT_TRUE(TypeBuilder<TestExtraMixin>()
                    .property("mixinCode", &TestExtraMixin::mixinCode)
                    .registerInto(reg)
                    .ok());

    EXPECT_TRUE(TypeBuilder<TestDerived>()
                    .base<TestBase>()
                    .base<TestExtraMixin>()
                    .property("label", &TestDerived::label)
                    .property("derivedCount", &TestDerived::derivedCount)
                    .registerInto(reg)
                    .ok());

    EXPECT_TRUE((reg.isDerivedFrom<TestDerived, TestBase>()));
    EXPECT_TRUE((reg.isDerivedFrom<TestDerived, TestExtraMixin>()));
    EXPECT_FALSE((reg.isDerivedFrom<TestBase, TestDerived>()));

    const auto derivedList = reg.derivedTypes(typeIdOf<TestBase>(), true);
    EXPECT_EQ(static_cast<size_t>(1), derivedList.size());
    EXPECT_EQ(typeIdOf<TestDerived>(), derivedList[0]);

    // Safe casts (including non-primary base offset adjustment)
    auto objRes = reg.createInstance(typeIdOf<TestDerived>());
    EXPECT_TRUE(objRes.ok());
    ReflectedObject obj = *objRes;
    TestDerived* rawDerived = obj.as<TestDerived>(reg);
    EXPECT_TRUE(rawDerived != nullptr);
    rawDerived->baseTag = 77;
    rawDerived->mixinCode = 99;

    // Cast to second base adjusts pointer properly without UB.
    TestExtraMixin* mixinPtr = obj.as<TestExtraMixin>(reg);
    EXPECT_TRUE(mixinPtr != nullptr);
    EXPECT_EQ(99, mixinPtr->mixinCode);

    // Unrelated type cast returns nullptr safely.
    EXPECT_TRUE(obj.as<InvalidAlignmentDummy>(reg) == nullptr);

    // Inherited properties appear base-first and can be read/written on Derived instances.
    const auto allProps = reg.allProperties(typeIdOf<TestDerived>(), true);
    EXPECT_EQ(static_cast<size_t>(5), allProps.size());
    EXPECT_STREQ(std::string("baseTag"), allProps[0].name);

    const auto readMixin = reg.getProperty(obj.cref(), "mixinCode");
    EXPECT_TRUE(readMixin.ok());
    EXPECT_EQ(static_cast<int64_t>(99), *readMixin->asInt());

    EXPECT_TRUE(reg.setProperty(obj.ref(), "baseTag", PropertyValue(int32_t{123})).ok);
    EXPECT_EQ(123, rawDerived->baseTag);

    // Unregistering a base with active derived types is refused.
    EXPECT_FALSE(reg.unregisterType(typeIdOf<TestBase>()).ok);

    // Inheritance cycle rejection: A -> B -> A.
    TypeInfo cycleA;
    cycleA.name = "burhan::test::CycleA";
    cycleA.id = hashTypeName(cycleA.name);
    TypeInfo cycleB;
    cycleB.name = "burhan::test::CycleB";
    cycleB.id = hashTypeName(cycleB.name);
    cycleB.baseTypes.push_back(BaseRelation{cycleA.id, nullptr, nullptr});
    cycleA.baseTypes.push_back(BaseRelation{cycleB.id, nullptr, nullptr});
    EXPECT_TRUE(reg.registerType(cycleB).ok());
    const auto cycleRes = reg.registerType(cycleA);
    EXPECT_FALSE(cycleRes.ok());
    EXPECT_TRUE(cycleRes.error().find("cycle") != std::string::npos);
}

TEST(reflect_enforces_property_constraints_attributes_and_methods) {
    TypeRegistry reg;
    EXPECT_TRUE(registerCoreReflectionTypes(reg).ok);

    PropertyConstraints range01;
    range01.hasMin = true;
    range01.minValue = 0.0;
    range01.hasMax = true;
    range01.maxValue = 1.0;

    MethodInfo computeMethod;
    computeMethod.name = "computeSum";
    computeMethod.displayName = "Compute Sum";
    computeMethod.isConst = true;
    computeMethod.returnType = typeIdOf<int32_t>();
    computeMethod.parameters = {{"delta", typeIdOf<int32_t>(), "Offset", false, {}}};
    computeMethod.invoke = [](ReflectedRef ref,
                              std::span<const PropertyValue> args) -> Expected<PropertyValue> {
        if (args.empty()) return Expected<PropertyValue>::failure("missing delta argument");
        auto delta = args[0].asInt();
        if (!delta) return delta.status();
        const auto* self = static_cast<const TestDerived*>(ref.data);
        return PropertyValue(static_cast<int32_t>(self->computeSum(static_cast<int>(*delta))));
    };

    EXPECT_TRUE(TypeBuilder<TestDerived>()
                    .property("baseWeight", &TestDerived::baseWeight,
                              {"Weight", "Physics", "Normalized weight",
                               PropertyFlags::Serializable | PropertyFlags::EditorVisible,
                               range01, {{"unit", "kg"}}})
                    .property("baseTag", &TestDerived::baseTag,
                              {"Tag", "Core", "Read only tag", PropertyFlags::ReadOnly, {}, {}})
                    .method(std::move(computeMethod))
                    .registerInto(reg)
                    .ok());

    TestDerived instance;
    instance.baseTag = 10;
    instance.derivedCount = 5;
    ReflectedRef ref = ReflectedRef::from(instance);

    // Valid write
    EXPECT_TRUE(reg.setProperty(ref, "baseWeight", PropertyValue(0.75)).ok);
    EXPECT_NEAR(0.75, instance.baseWeight, 1e-6);

    // Out-of-range write rejected, original value preserved
    EXPECT_FALSE(reg.setProperty(ref, "baseWeight", PropertyValue(1.5)).ok);
    EXPECT_NEAR(0.75, instance.baseWeight, 1e-6);

    // NaN rejected
    EXPECT_FALSE(
        reg.setProperty(ref, "baseWeight", PropertyValue(std::numeric_limits<double>::quiet_NaN())).ok);
    EXPECT_NEAR(0.75, instance.baseWeight, 1e-6);

    // ReadOnly property rejected
    EXPECT_FALSE(reg.setProperty(ref, "baseTag", PropertyValue(int32_t{99})).ok);
    EXPECT_EQ(10, instance.baseTag);

    // Attribute query
    const auto prop = reg.findProperty(typeIdOf<TestDerived>(), "baseWeight");
    EXPECT_TRUE(prop.has_value());
    EXPECT_STREQ(std::string("kg"), std::string(*prop->findAttribute("unit")));

    // Method invocation
    const std::vector<PropertyValue> args{PropertyValue(int32_t{7})};
    const auto callRes = reg.invokeMethod(ref, "computeSum", args);
    EXPECT_TRUE(callRes.ok());
    EXPECT_EQ(static_cast<int64_t>(22), *callRes->asInt());
}

TEST(reflect_supports_multiple_module_registrations_and_conflicts) {
    TypeRegistry reg;
    EXPECT_TRUE(registerCoreReflectionTypes(reg).ok);

    // Register scene module cleanly
    EXPECT_TRUE(scene::registerSceneReflectionTypes(reg).ok);
    EXPECT_TRUE(reg.isModuleRegistered("scene"));
    EXPECT_TRUE(reg.hasType(typeIdOf<LightComponent>()));
    EXPECT_TRUE(reg.hasType(typeIdOf<PbrMaterial>()));
    EXPECT_TRUE(reg.validateRegistry().ok);

    // Duplicate module registration rejected
    const Status dupMod = reg.registerModule("scene", [](TypeRegistry&) { return Status::success(); });
    EXPECT_FALSE(dupMod.ok);

    // Conflicting registration from another module fails cleanly and rolls back that module.
    const Status conflictMod = reg.registerModule("conflicting_mod", [](TypeRegistry& r) {
        return TypeBuilder<LightComponent>().module("conflicting_mod").registerInto(r).status();
    });
    EXPECT_FALSE(conflictMod.ok);
    EXPECT_FALSE(reg.isModuleRegistered("conflicting_mod"));

    // Scene component reflection round-trip and JSON schema generation
    LightComponent light;
    light.type = LightType::Spot;
    light.intensity = 12.5f;
    light.spotAngleDegrees = 35.0f;
    const auto json = reg.serializeToJson(ConstReflectedRef::from(light));
    EXPECT_TRUE(json.ok());
    EXPECT_NEAR(12.5, (*json)["intensity"].get<double>(), 1e-4);

    LightComponent restored;
    EXPECT_TRUE(reg.deserializeFromJson(ReflectedRef::from(restored), *json).ok);
    EXPECT_EQ(static_cast<int>(LightType::Spot), static_cast<int>(restored.type));
    EXPECT_NEAR(12.5, restored.intensity, 1e-4);
    EXPECT_NEAR(35.0, restored.spotAngleDegrees, 1e-4);

    const auto schema = reg.toSchemaJson(typeIdOf<LightComponent>());
    EXPECT_TRUE(schema.ok());
    EXPECT_TRUE((*schema)["properties"].contains("intensity"));
    EXPECT_NEAR(100000.0, (*schema)["properties"]["intensity"]["maximum"].get<double>(), 1e-3);

    // Module unregister removes only that module's types
    const size_t before = reg.typeCount();
    const size_t removed = reg.unregisterModule("scene");
    EXPECT_TRUE(removed >= 10);
    EXPECT_EQ(before - removed, reg.typeCount());
    EXPECT_FALSE(reg.hasType(typeIdOf<LightComponent>()));
    EXPECT_TRUE(reg.hasType(typeIdOf<glm::vec3>()));
}

TEST(reflect_validate_registry_catches_unresolved_property_type) {
    TypeRegistry reg;
    TypeInfo custom;
    custom.name = "burhan::test::DanglingPropOwner";
    PropertyInfo prop;
    prop.name = "missing";
    prop.typeId = hashTypeName("burhan::test::MissingType");
    custom.properties.push_back(prop);
    EXPECT_TRUE(reg.registerType(std::move(custom)).ok());

    const Status valid = reg.validateRegistry();
    EXPECT_FALSE(valid.ok);
    EXPECT_TRUE(valid.error.find("unregistered") != std::string::npos);
}

TEST(reflect_concurrent_lookups_and_registrations_are_thread_safe) {
    TypeRegistry reg;
    EXPECT_TRUE(registerCoreReflectionTypes(reg).ok);

    std::atomic<bool> start{false};
    std::atomic<int> errors{0};

    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t]() {
            while (!start.load(std::memory_order_acquire)) {
            }
            for (int i = 0; i < 40; ++i) {
                const std::string name =
                    "burhan::test::ConcurrentType_" + std::to_string(t) + "_" + std::to_string(i);
                TypeInfo info;
                info.name = name;
                info.moduleName = "concurrent";
                info.kind = TypeKind::Struct;
                info.size = 4;
                info.alignment = 4;
                if (!reg.registerType(std::move(info)).ok()) {
                    errors.fetch_add(1);
                }
                if (!reg.findType("glm::vec3") || !reg.findType(name)) {
                    errors.fetch_add(1);
                }
            }
        });
    }

    start.store(true, std::memory_order_release);
    for (auto& th : threads) {
        th.join();
    }
    EXPECT_EQ(0, errors.load());
    EXPECT_TRUE(reg.typeCount() >= 160);
}

TEST(reflect_reports_errors_through_error_reporter_and_supports_name_inheritance_and_diagnostics) {
    TypeRegistry reg;
    CollectingErrorHandler collector;
    ErrorReporter reporter;
    reporter.setHandler(&collector);
    reg.setErrorReporter(&reporter);

    TypeInfo base;
    base.name = "burhan::test::BaseEntity";
    base.kind = TypeKind::Class;
    base.size = 8;
    base.alignment = 4;
    EXPECT_TRUE(reg.registerType(base).ok());

    TypeInfo derived;
    derived.name = "burhan::test::DerivedEntity";
    derived.kind = TypeKind::Class;
    derived.size = 16;
    derived.alignment = 4;
    derived.baseTypes.push_back(BaseRelation{hashTypeName(base.name), nullptr, nullptr});
    EXPECT_TRUE(reg.registerType(derived).ok());

    EXPECT_TRUE(reg.isDerivedFrom("burhan::test::DerivedEntity", "burhan::test::BaseEntity"));
    EXPECT_FALSE(reg.isDerivedFrom("burhan::test::BaseEntity", "burhan::test::DerivedEntity"));
    EXPECT_FALSE(reg.unregisterType(hashTypeName(base.name)).ok);  // blocked by derived type
    EXPECT_TRUE(reg.unregisterType(hashTypeName(derived.name)).ok);
    EXPECT_TRUE(reg.unregisterType(hashTypeName(base.name)).ok);

    // Duplicate/invalid registration reports Reflection error to ErrorReporter.
    TypeInfo dup;
    dup.name = "burhan::test::DupType";
    dup.kind = TypeKind::Struct;
    dup.size = 4;
    dup.alignment = 4;
    EXPECT_TRUE(reg.registerType(dup).ok());
    EXPECT_FALSE(reg.registerType(dup).ok());
    EXPECT_TRUE(collector.count() >= 1);
    EXPECT_EQ(static_cast<int32_t>(ErrorCategory::Reflection),
              static_cast<int32_t>(collector.errors().back().category));
    EXPECT_TRUE(reg.diagnostics().find("TypeRegistry") != std::string::npos);
    EXPECT_TRUE(&TypeRegistry::global() == &TypeRegistry::instance());
}
