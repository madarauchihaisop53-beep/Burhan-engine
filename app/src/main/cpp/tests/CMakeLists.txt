# Native engine test suite (host only).
get_filename_component(BURHAN_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../assets" ABSOLUTE)

add_executable(burhan_tests
    main.cpp
    test_math.cpp
    test_scene.cpp
    test_undo.cpp
    test_serializer.cpp
    test_renderer.cpp
    test_gltf.cpp
    test_scripting.cpp
    test_physics.cpp
    test_ai_tools.cpp
    test_editor_session.cpp
    test_play_mode.cpp
    test_native_bridge.cpp
    test_core.cpp
    test_rhi.cpp
    test_bart.cpp
    test_ssao.cpp
    test_error.cpp
    test_event.cpp
    test_module.cpp
    test_reflect.cpp
    test_config.cpp
)
target_link_libraries(burhan_tests PRIVATE burhan_engine_core)
target_compile_definitions(burhan_tests PRIVATE
    BURHAN_SHADER_DIR="${BURHAN_ASSETS_DIR}/shaders"
    BURHAN_ASSET_DIR="${BURHAN_ASSETS_DIR}"
)
target_include_directories(burhan_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(burhan_tests PRIVATE -Wall -Wextra)

add_test(NAME burhan_native_tests COMMAND burhan_tests)
