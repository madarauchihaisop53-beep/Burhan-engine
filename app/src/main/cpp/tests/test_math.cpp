#include "math/frustum.hpp"
#include "math/ray.hpp"
#include "rendering/camera.hpp"
#include "rendering/gizmo.hpp"
#include "test_framework.hpp"

using namespace burhan;

TEST(frustum_contains_visible_and_rejects_behind_camera) {
    Camera camera;
    camera.setViewport(1280, 720);
    camera.setOrbit(glm::vec3(0.0f), 10.0f, 0.0f, 0.0f);
    const Frustum frustum = camera.frustum();

    AABB inFront;
    inFront.grow(glm::vec3(-0.5f));
    inFront.grow(glm::vec3(0.5f));
    EXPECT_TRUE(frustum.containsAABB(inFront));

    AABB sphere;
    EXPECT_TRUE(frustum.containsSphere(glm::vec3(0.0f), 0.4f));

    AABB behind;
    behind.grow(glm::vec3(-0.5f, -0.5f, 40.0f));
    behind.grow(glm::vec3(0.5f, 0.5f, 41.0f));
    EXPECT_FALSE(frustum.containsAABB(behind));
}

TEST(ray_aabb_and_sphere_intersection) {
    Ray ray;
    ray.origin = glm::vec3(0.0f, 0.0f, 5.0f);
    ray.direction = glm::vec3(0.0f, 0.0f, -1.0f);
    AABB box;
    box.grow(glm::vec3(-1.0f));
    box.grow(glm::vec3(1.0f));
    RayHit hit;
    EXPECT_TRUE(intersectRayAABB(ray, box, &hit));
    EXPECT_NEAR(4.0, hit.t, 1e-3);
    EXPECT_NEAR(1.0, hit.point.z, 1e-3);  // ray enters on the +Z face

    RayHit sphereHit;
    EXPECT_TRUE(intersectRaySphere(ray, glm::vec3(0.0f), 1.0f, &sphereHit));
    EXPECT_NEAR(4.0, sphereHit.t, 1e-3);

    Ray miss;
    miss.origin = glm::vec3(0.0f, 10.0f, 5.0f);
    miss.direction = glm::vec3(0.0f, 0.0f, -1.0f);
    EXPECT_FALSE(intersectRayAABB(miss, box, nullptr));
}

TEST(camera_screen_ray_matches_viewport_centre) {
    Camera camera;
    camera.setViewport(800, 600);
    camera.setOrbit(glm::vec3(0.0f, 0.0f, 0.0f), 5.0f, 0.0f, 0.0f);
    const Ray ray = camera.screenRay(400.0f, 300.0f);
    const glm::vec3 forward = camera.forward();
    EXPECT_NEAR(forward.x, ray.direction.x, 1e-3);
    EXPECT_NEAR(forward.y, ray.direction.y, 1e-3);
    EXPECT_NEAR(forward.z, ray.direction.z, 1e-3);
}

TEST(orbit_camera_clamps_pitch_and_zooms_exponentially) {
    Camera camera;
    camera.setOrbit(glm::vec3(0.0f), 10.0f, 0.0f, 0.0f);
    camera.orbit(0.0f, 500.0f);
    EXPECT_NEAR(89.0, camera.pitchDegrees(), 1e-3);
    const float before = camera.distance();
    camera.dolly(1.0f);
    EXPECT_TRUE(camera.distance() < before);
    camera.dolly(-1.0f);
    EXPECT_NEAR(before, camera.distance(), 1e-2);
}

TEST(gizmo_picks_the_x_axis_handle) {
    Camera camera;
    camera.setViewport(1000, 800);
    camera.setOrbit(glm::vec3(0.0f), 8.0f, 45.0f, 25.0f);
    const glm::vec3 origin(0.0f);
    const float handleScale = gizmoHandleScaleForCamera(origin, camera.position(), camera.fovYDegrees());
    // Aim at a point 60% along the X handle.
    const glm::vec3 target = origin + glm::vec3(handleScale * 0.6f, 0.0f, 0.0f);
    const glm::vec4 clip = camera.viewProjectionMatrix() * glm::vec4(target, 1.0f);
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    const float pixelX = (ndc.x * 0.5f + 0.5f) * 1000.0f;
    const float pixelY = (1.0f - (ndc.y * 0.5f + 0.5f)) * 800.0f;
    const Ray ray = camera.screenRay(pixelX, pixelY);
    const GizmoPick pick = pickGizmoAxis(ray, origin, GizmoMode::Translate, handleScale, camera.viewMatrix());
    EXPECT_TRUE(pick.valid());
    EXPECT_EQ(kGizmoAxisX, pick.axis);
}

TEST(gizmo_translate_drag_respects_grab_offset) {
    const glm::vec3 origin(1.0f, 2.0f, 3.0f);
    Ray ray;
    ray.origin = glm::vec3(1.0f, 10.0f, 3.0f);
    ray.direction = glm::vec3(0.0f, -1.0f, 0.0f);
    // The ray crosses the X axis at x = 1.
    float t = 0.0f;
    EXPECT_TRUE(closestPointOnLine(ray, origin, axisDirection(kGizmoAxisX), &t));
    EXPECT_NEAR(0.0, t, 1e-3);
    glm::vec3 moved;
    EXPECT_TRUE(dragTranslateAxis(ray, origin, kGizmoAxisX, 0.0f, &moved));
    EXPECT_NEAR(1.0, moved.x, 1e-3);
}

TEST(gizmo_scale_drag_scales_only_the_dragged_axis) {
    const glm::vec3 origin(0.0f);
    Ray ray;
    ray.origin = glm::vec3(4.0f, 5.0f, 0.0f);
    ray.direction = glm::vec3(0.0f, -1.0f, 0.0f);
    glm::vec3 scale(1.0f);
    EXPECT_TRUE(dragScaleAxis(ray, origin, kGizmoAxisX, 2.0f, glm::vec3(1.0f), &scale));
    EXPECT_NEAR(2.0, scale.x, 1e-2);
    EXPECT_NEAR(1.0, scale.y, 1e-4);
}
