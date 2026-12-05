# BURHAN ENGINE - native build (Android and host).
#
# Android: produces libburhan_engine.so consumed by the Kotlin editor through JNI.
# Host:    produces the same core as a static library plus the native test suite,
#          so engine logic can be verified on CI without an emulator or GPU.
cmake_minimum_required(VERSION 3.22)
project(burhan_engine LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE AND NOT ANDROID)
    set(CMAKE_BUILD_TYPE Debug)
endif()

get_filename_component(BURHAN_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
set(BURHAN_THIRD_PARTY "${BURHAN_REPO_ROOT}/third_party")
option(BURHAN_BUILD_TESTS "Build the native engine test suite" OFF)
option(BURHAN_WARNINGS_AS_ERRORS "Treat engine warnings as errors" OFF)

if(NOT EXISTS "${BURHAN_THIRD_PARTY}/glm/glm/glm.hpp")
    message(FATAL_ERROR "Vendored dependencies missing: expected ${BURHAN_THIRD_PARTY}/glm/glm/glm.hpp")
endif()

set(BURHAN_CORE_SOURCES
    core/log.cpp
    core/uuid.cpp
    core/time.cpp
    core/memory.cpp
    core/jobs.cpp
    core/profile.cpp
    core/error.cpp
    core/event.cpp
    core/reflect.cpp
    core/config.cpp
    core/config_reflect.cpp
    math/frustum.cpp
    math/ray.cpp
    rhi/rhi.cpp
    rhi/gl_device.cpp
    rhi/null_device.cpp
    rhi/cmd_list.cpp
    rhi/gl_cmd_list.cpp
    rendering/gl_api.cpp
    rendering/shader.cpp
    rendering/mesh.cpp
    rendering/texture.cpp
    rendering/material.cpp
    rendering/camera.cpp
    rendering/capability_tier.cpp
    rendering/procedural.cpp
    rendering/gizmo.cpp
    rendering/shadow_map.cpp
    rendering/renderer.cpp
    scene/entity.cpp
    scene/scene.cpp
    scene/scene_reflection.cpp
    scene/commands.cpp
    scene/serializer.cpp
    assets/texture_loader.cpp
    assets/gltf_importer.cpp
    assets/asset_database.cpp
    physics/physics_world.cpp
    scripting/script_system.cpp
    ai/tool_registry.cpp
    ai/builtin_tools.cpp
    platform/file_system.cpp
    runtime/engine.cpp
    editor_bridge/editor_session.cpp
    editor_bridge/native_bridge.cpp
)

# --- Lua 5.4.7 (vendored, compiled as C) ---------------------------------------
file(GLOB BURHAN_LUA_SOURCES "${BURHAN_THIRD_PARTY}/lua/*.c")
add_library(burhan_lua STATIC ${BURHAN_LUA_SOURCES})
target_include_directories(burhan_lua PUBLIC "${BURHAN_THIRD_PARTY}/lua")
set_target_properties(burhan_lua PROPERTIES C_STANDARD 11)

# --- Engine core --------------------------------------------------------------
# core/jobs.cpp owns a std::thread pool: ask CMake for threads rather than assuming -lpthread.
find_package(Threads REQUIRED)
add_library(burhan_engine_core STATIC ${BURHAN_CORE_SOURCES})
target_include_directories(burhan_engine_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${BURHAN_THIRD_PARTY}"
    "${BURHAN_THIRD_PARTY}/glm"
)
target_link_libraries(burhan_engine_core PUBLIC burhan_lua Threads::Threads)
target_compile_definitions(burhan_engine_core PUBLIC
    GLM_ENABLE_EXPERIMENTAL
    STBI_NO_STDIO
)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(burhan_engine_core PRIVATE -Wall -Wextra -Wpedantic)
    if(BURHAN_WARNINGS_AS_ERRORS)
        target_compile_options(burhan_engine_core PRIVATE -Werror)
    endif()
endif()

if(ANDROID)
    # Cross-check every hand-declared GL constant against the Khronos headers.
    target_compile_definitions(burhan_engine_core PUBLIC BURHAN_VERIFY_GL_CONSTANTS)

    add_library(burhan_engine SHARED
        editor_bridge/jni_bridge.cpp
        platform/android_platform.cpp
    )
    target_link_libraries(burhan_engine PRIVATE
        burhan_engine_core
        android
        log
        EGL
        GLESv3
    )
    target_link_options(burhan_engine PRIVATE "-Wl,--no-undefined")
    set_target_properties(burhan_engine PROPERTIES OUTPUT_NAME "burhan_engine")
else()
    # Host builds also compile the Android sources as empty translation units so that
    # accidental platform leakage into shared headers is caught early.
    target_sources(burhan_engine_core PRIVATE platform/android_platform.cpp)
endif()

# --- Android source compile check (host) ---------------------------------------
# The Android-only translation units cannot be built here without the NDK, but they can be
# type-checked against a small API shim. This catches broken includes, wrong JNI arity and
# signature drift long before a device build. It is a compile check, not a device test.
option(BURHAN_ANDROID_COMPILE_CHECK "Type-check Android sources on the host via an API shim" OFF)
if(BURHAN_ANDROID_COMPILE_CHECK AND NOT ANDROID)
    add_library(burhan_android_compile_check OBJECT
        editor_bridge/jni_bridge.cpp
        platform/android_platform.cpp
    )
    target_include_directories(burhan_android_compile_check PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/android_shim"
        "${BURHAN_THIRD_PARTY}"
        "${BURHAN_THIRD_PARTY}/glm"
        # Real Khronos headers: the GL constant static_asserts now run on the host too.
        "${BURHAN_THIRD_PARTY}/khronos"
    )
    target_compile_definitions(burhan_android_compile_check PRIVATE
        __ANDROID__
        BURHAN_VERIFY_GL_CONSTANTS
    )
    target_link_libraries(burhan_android_compile_check PRIVATE burhan_engine_core)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(burhan_android_compile_check PRIVATE -Wall -Wextra)
    endif()
endif()

if(BURHAN_BUILD_TESTS AND NOT ANDROID)
    enable_testing()
    add_subdirectory(tests)
endif()
