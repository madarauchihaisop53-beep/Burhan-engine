// RHI contract tests (P0.2a).
//
// These run with no GPU. The null backend proves the *contract* (validation, handle lifetime,
// accounting) and the GL backend is driven through the recording mock, which proves the backend asks
// the driver for the right things. Anything visual stays unverified here — that needs a device.

#include "mock_gl.hpp"
#include "rhi/gl_device.hpp"
#include "rhi/gl_cmd_list.hpp"
#include "rhi/null_cmd_list.hpp"
#include "rhi/render_graph.hpp"
#include "tests/mock_gl.hpp"
#include "rhi/null_device.hpp"
#include "rhi/rhi.hpp"
#include "test_framework.hpp"
#include "rhi/gpu_timing.hpp"

#include <map>
#include <set>

using namespace burhan;

namespace {

rhi::TextureDesc depthTarget(int size) {
    rhi::TextureDesc desc;
    desc.extent = {size, size};
    desc.format = rhi::Format::Depth24;
    desc.renderTarget = true;
    return desc;
}

rhi::TextureDesc colourTarget(int width, int height, bool srgb) {
    rhi::TextureDesc desc;
    desc.extent = {width, height};
    desc.format = srgb ? rhi::Format::Rgba8Srgb : rhi::Format::Rgba8Unorm;
    desc.renderTarget = true;
    return desc;
}

}  // namespace

TEST(rhi_format_table_is_self_consistent_and_honest) {
    for (int i = 0; i < static_cast<int>(rhi::Format::Count); ++i) {
        const rhi::FormatInfo& info = rhi::formatInfo(static_cast<rhi::Format>(i));
        EXPECT_TRUE(info.name != nullptr);
        EXPECT_TRUE(info.bytesPerPixel > 0);
        if (info.available) {
            EXPECT_TRUE(info.internalFormat != 0);
            EXPECT_TRUE(info.pixelFormat != 0);
            EXPECT_TRUE(info.pixelType != 0);
            EXPECT_STREQ(std::string(""), std::string(info.unavailableReason));
        } else {
            // An unavailable format must say why, and must not carry a made-up GL format.
            EXPECT_TRUE(info.internalFormat == 0);
            EXPECT_TRUE(std::string(info.unavailableReason).size() > 10);
        }
        if (info.depth) {
            EXPECT_FALSE(info.srgb);
        }
    }
    // Only the sRGB format is sRGB; HDR is a linear float target, not an sRGB one.
    EXPECT_TRUE(rhi::formatInfo(rhi::Format::Rgba8Srgb).srgb);
    EXPECT_FALSE(rhi::formatInfo(rhi::Format::Rgba8Unorm).srgb);
    EXPECT_TRUE(rhi::formatInfo(rhi::Format::Rgba16f).available);
    EXPECT_FALSE(rhi::formatInfo(rhi::Format::Rgba16f).srgb);
    EXPECT_TRUE(rhi::formatInfo(rhi::Format::Rgba16f).bytesPerPixel == 8);
    EXPECT_STREQ(std::string("Rgba8Unorm"), std::string(rhi::formatName(rhi::Format::Rgba8Unorm)));
}

TEST(rhi_rejects_invalid_descriptions_with_a_reason) {
    rhi::NullDevice device;
    std::string error;

    rhi::TextureDesc empty;
    EXPECT_FALSE(device.createTexture(empty, &error));
    EXPECT_TRUE(error.find("extent") != std::string::npos);

    error.clear();
    rhi::TextureDesc tooBig;
    tooBig.extent = {8192, 8192};  // null backend caps at 4096
    EXPECT_FALSE(device.createTexture(tooBig, &error));
    EXPECT_TRUE(error.find("max size") != std::string::npos);

    error.clear();
    rhi::TextureDesc badMips;
    badMips.extent = {8, 8};
    badMips.mipLevels = 9;  // an 8x8 chain has 4 levels
    EXPECT_FALSE(device.createTexture(badMips, &error));
    EXPECT_TRUE(error.find("chain") != std::string::npos);

    error.clear();
    rhi::TextureDesc depthWithPixels = depthTarget(64);
    const unsigned char pixel = 0;
    depthWithPixels.pixels = &pixel;
    EXPECT_FALSE(device.createTexture(depthWithPixels, &error));
    EXPECT_TRUE(error.find("depth") != std::string::npos);

    error.clear();
    rhi::BufferDesc emptyBuffer;
    EXPECT_FALSE(device.createBuffer(emptyBuffer, &error));
    EXPECT_TRUE(error.find("size") != std::string::npos);

    // Nothing was created by any of the failures above.
    EXPECT_TRUE(device.stats().creates == 0);
    EXPECT_EQ(0, device.stats().textures);
}

TEST(rhi_handles_are_generation_checked) {
    rhi::NullDevice device;
    std::string error;
    const rhi::TextureHandle first = device.createTexture(colourTarget(64, 64, false), &error);
    EXPECT_TRUE(static_cast<bool>(first));
    EXPECT_TRUE(device.destroyTexture(first));
    // The same handle is dead, and stays dead while the slot is reused.
    EXPECT_FALSE(device.destroyTexture(first));
    EXPECT_TRUE(device.textureDesc(first) == nullptr);

    const rhi::TextureHandle second = device.createTexture(colourTarget(64, 64, false), &error);
    EXPECT_TRUE(static_cast<bool>(second));
    EXPECT_TRUE(second != first);
    EXPECT_FALSE(device.destroyTexture(first));
    EXPECT_TRUE(device.textureDesc(second) != nullptr);
    EXPECT_TRUE(device.destroyTexture(second));

    // Handles a device never issued are refused, including id 0.
    EXPECT_FALSE(device.destroyTexture(rhi::TextureHandle{0}));
    EXPECT_FALSE(device.destroyTexture(rhi::TextureHandle{0xDEADBEEFu}));
    EXPECT_FALSE(device.updateBuffer(rhi::BufferHandle{0}, 0, &first, 4));
}

TEST(rhi_null_device_accounts_for_resources) {
    rhi::NullDevice device;
    std::string error;
    const rhi::TextureHandle colour = device.createTexture(colourTarget(128, 64, true), &error);
    const rhi::TextureHandle depth = device.createTexture(depthTarget(256), &error);
    EXPECT_TRUE(static_cast<bool>(colour));
    EXPECT_TRUE(static_cast<bool>(depth));

    const unsigned char data[16] = {};
    rhi::BufferDesc buffer;
    buffer.usage = rhi::BufferUsage::Vertex;
    buffer.bytes = sizeof(data);
    buffer.data = data;
    const rhi::BufferHandle vb = device.createBuffer(buffer, &error);
    EXPECT_TRUE(static_cast<bool>(vb));

    rhi::DeviceStats stats = device.stats();
    EXPECT_EQ(2, stats.textures);
    EXPECT_EQ(1, stats.buffers);
    EXPECT_TRUE(stats.creates == 3);
    // 128x64x4 = 32768, 256x256x4 = 262144.
    EXPECT_TRUE(stats.textureBytes == 32768u + 262144u);
    EXPECT_TRUE(stats.bufferBytes == sizeof(data));
    // Neither texture carried pixels; only the buffer was uploaded.
    EXPECT_TRUE(stats.uploads == 1);
    EXPECT_TRUE(stats.uploadBytes == sizeof(data));

    // Out-of-range writes are refused, in-range ones are counted.
    const unsigned char patch[4] = {};
    EXPECT_FALSE(device.updateBuffer(vb, sizeof(data) - 2, patch, 4));
    EXPECT_TRUE(device.updateBuffer(vb, 0, patch, 4));
    EXPECT_FALSE(device.updateBuffer(vb, 0, nullptr, 4));
    EXPECT_TRUE(device.stats().uploads == 2);

    device.waitIdle();
    EXPECT_EQ(1, device.idleCalls());
    EXPECT_TRUE(device.destroyBuffer(vb));
    EXPECT_EQ(0, device.stats().buffers);
    EXPECT_TRUE(device.stats().bufferBytes == 0);
    EXPECT_TRUE(!device.calls().empty());
}

TEST(rhi_gl_backend_asks_the_driver_for_the_right_calls) {
    GlApi gl;
    burhan_test::installMockGl(&gl);
    burhan_test::MockGl::instance().reset();
    burhan_test::installMockGl(&gl);

    rhi::GlDevice device(&gl);
    std::string error;
    EXPECT_TRUE(device.initialize(&error));
    EXPECT_STREQ(std::string("MockRenderer"), std::string(device.capabilities().renderer));
    EXPECT_EQ(4096, device.capabilities().maxTextureSize);
    EXPECT_EQ(16, device.capabilities().maxTextureUnits);

    const rhi::TextureHandle texture = device.createTexture(colourTarget(32, 16, true), &error);
    EXPECT_TRUE(static_cast<bool>(texture));
    EXPECT_TRUE(device.nativeTexture(texture) != 0);
    EXPECT_EQ(1, burhan_test::MockGl::instance().textureCreations);
    EXPECT_EQ(1, burhan_test::MockGl::instance().texImage2DCalls);
    // sRGB format must map to GL_SRGB8_ALPHA8, not RGBA8.
    EXPECT_EQ(static_cast<int>(gl::kSrgb8Alpha8),
              burhan_test::MockGl::instance().lastTexImageInternalFormat);
    EXPECT_TRUE(burhan_test::MockGl::instance().texParameteriCalls >= 4);

    const unsigned char vertices[12] = {};
    rhi::BufferDesc buffer;
    buffer.usage = rhi::BufferUsage::Vertex;
    buffer.bytes = sizeof(vertices);
    buffer.data = vertices;
    buffer.dynamic = true;
    const rhi::BufferHandle vb = device.createBuffer(buffer, &error);
    EXPECT_TRUE(static_cast<bool>(vb));
    EXPECT_EQ(1, burhan_test::MockGl::instance().bufferDataCalls);
    EXPECT_TRUE(burhan_test::MockGl::instance().lastBufferDataBytes == sizeof(vertices));
    EXPECT_TRUE(device.updateBuffer(vb, 0, vertices, 4));
    EXPECT_EQ(1, burhan_test::MockGl::instance().bufferSubDataCalls);

    EXPECT_TRUE(device.destroyTexture(texture));
    EXPECT_EQ(1, burhan_test::MockGl::instance().textureDeletions);
    EXPECT_TRUE(device.destroyBuffer(vb));
    EXPECT_EQ(1, burhan_test::MockGl::instance().bufferDeletions);
    // Releasing twice is a no-op, not a double free.
    EXPECT_FALSE(device.destroyTexture(texture));

    device.waitIdle();
    EXPECT_EQ(1, burhan_test::MockGl::instance().finishCalls);
    EXPECT_EQ(0, device.stats().textures);
    EXPECT_EQ(0, device.stats().buffers);
}

TEST(rhi_gl_backend_fails_loudly_without_a_function_table) {
    rhi::GlDevice device(nullptr);
    std::string error;
    EXPECT_FALSE(device.initialize(&error));
    EXPECT_TRUE(error.find("null") != std::string::npos);

    // An incomplete table must be reported by name rather than crashing on a null pointer later.
    GlApi partial;
    burhan_test::installMockGl(&partial);
    partial.TexImage2D = nullptr;
    rhi::GlDevice incomplete(&partial);
    error.clear();
    EXPECT_FALSE(incomplete.initialize(&error));
    EXPECT_TRUE(error.find("TexImage2D") != std::string::npos);
}

TEST(rhi_gl_backend_releases_resources_on_shutdown) {
    GlApi gl;
    burhan_test::installMockGl(&gl);
    burhan_test::MockGl::instance().reset();
    burhan_test::installMockGl(&gl);
    std::string error;
    {
        rhi::GlDevice device(&gl);
        EXPECT_TRUE(device.initialize(&error));
        EXPECT_TRUE(static_cast<bool>(device.createTexture(colourTarget(16, 16, false), &error)));
        EXPECT_TRUE(static_cast<bool>(device.createTexture(depthTarget(64), &error)));
        EXPECT_EQ(2, device.stats().textures);
    }  // destructor must delete both GL names, not leak them
    EXPECT_EQ(2, burhan_test::MockGl::instance().textureDeletions);
}

// The command list exists so passes stop calling gl:: by hand. That is only a refactor if the calls it
// produces are the calls that were made before, so the expected sequence is written out rather than
// compared against whatever the implementation happens to emit now.
TEST(cmd_list_gl_emits_the_pipeline_state_in_the_documented_order) {
    GlApi gl;
    burhan_test::installMockGl(&gl);
    burhan_test::MockGl::instance().reset();
    burhan_test::installMockGl(&gl);

    auto commands = rhi::makeGlCmdList(gl);
    rhi::PipelineState state;
    state.depthTest = true;
    state.depthWrite = true;
    state.depthCompare = rhi::CompareOp::Less;
    state.blend = false;
    state.cull = rhi::CullMode::Front;
    state.polygonOffset = true;
    state.polygonOffsetFactor = 1.5f;
    state.polygonOffsetUnits = 3.0f;

    commands->clear(rhi::kClearDepth);
    commands->setPipeline(state);
    commands->endPass();
    commands->setViewport(0, 0, 320, 240);

    const std::vector<std::string> expected = {
        "clear:" + std::to_string(gl::kDepthBufferBit),
        "enable:" + std::to_string(gl::kDepthTest),
        "depthmask:1",
        "depthfunc:" + std::to_string(gl::kLess),
        "disable:" + std::to_string(gl::kBlend),
        "enable:" + std::to_string(gl::kCullFace),
        "cull:" + std::to_string(gl::kFront),
        "enable:" + std::to_string(gl::kPolygonOffsetFill),
        "polygonoffset:1.500000:3.000000",
        "disable:" + std::to_string(gl::kPolygonOffsetFill),
        "cull:" + std::to_string(gl::kBack),
    };
    const std::vector<std::string>& actual = burhan_test::MockGl::instance().events;
    EXPECT_EQ(expected.size(), actual.size());
    const size_t count = std::min(expected.size(), actual.size());
    for (size_t i = 0; i < count; ++i) {
        if (expected[i] != actual[i]) {
            EXPECT_STREQ(std::string("event ") + std::to_string(i) + ": " + expected[i],
                         std::string(actual[i]));
            break;
        }
    }
    EXPECT_TRUE(burhan_test::MockGl::instance().viewportWidth == 320);
}

TEST(cmd_list_null_records_state_without_a_context) {
    rhi::NullCmdList null;
    EXPECT_TRUE(null.stats().pipelineChanges == 0);
    rhi::PipelineState state;
    state.cull = rhi::CullMode::None;
    state.blend = true;
    null.clear(rhi::kClearColor | rhi::kClearDepth);
    null.setPipeline(state);
    null.endPass();
    null.setViewport(0, 0, 16, 16);
    EXPECT_TRUE(null.stats().clears == 1);
    EXPECT_TRUE(null.stats().lastClearFlags == (rhi::kClearColor | rhi::kClearDepth));
    EXPECT_TRUE(null.stats().pipelineChanges == 1);
    EXPECT_TRUE(null.stats().endPasses == 1);
    EXPECT_TRUE(null.stats().viewports == 1);
    EXPECT_TRUE(null.stats().hasPipeline);
    EXPECT_TRUE(null.stats().lastPipeline == state);
    EXPECT_TRUE(null.stats().lastPipeline.cull == rhi::CullMode::None);
    null.reset();
    EXPECT_TRUE(null.stats().pipelineChanges == 0);
    EXPECT_TRUE(null.stats().lastPipeline == rhi::PipelineState{});
}

TEST(cmd_list_pipeline_state_comparison_covers_every_field) {
    rhi::PipelineState a;
    rhi::PipelineState b;
    EXPECT_TRUE(a == b);
    b.depthWrite = false;
    EXPECT_TRUE(a != b);
    b = a;
    b.depthCompare = rhi::CompareOp::Lequal;
    EXPECT_TRUE(a != b);
    b = a;
    b.polygonOffsetUnits = 0.5f;
    EXPECT_TRUE(a != b);
    b = a;
    b.cull = rhi::CullMode::Front;
    EXPECT_TRUE(a != b);
}

// --- P0.2c: the resources the rendering systems now create through the device ---

TEST(rhi_null_device_creates_depth_framebuffers_with_validation) {
    rhi::NullDevice device;
    std::string error;
    rhi::TextureDesc colourDesc;
    colourDesc.extent = rhi::Extent{16, 16};
    colourDesc.format = rhi::Format::Rgba8Unorm;
    const rhi::TextureHandle colour = device.createTexture(colourDesc, &error);
    EXPECT_TRUE(static_cast<bool>(colour));

    rhi::FramebufferDesc desc;
    desc.extent = rhi::Extent{16, 16};
    desc.depth = colour;  // not a depth format: must be refused, not attached
    EXPECT_TRUE(!static_cast<bool>(device.createFramebuffer(desc, &error)));
    EXPECT_TRUE(error.find("depth") != std::string::npos);

    rhi::TextureDesc depthDesc;
    depthDesc.extent = rhi::Extent{16, 16};
    depthDesc.format = rhi::Format::Depth24;
    depthDesc.compareRefToTexture = true;
    const rhi::TextureHandle depth = device.createTexture(depthDesc, &error);
    EXPECT_TRUE(static_cast<bool>(depth));
    desc.depth = depth;
    const rhi::FramebufferHandle framebuffer = device.createFramebuffer(desc, &error);
    EXPECT_TRUE(static_cast<bool>(framebuffer));
    EXPECT_TRUE(device.stats().framebuffers == 1);
    EXPECT_TRUE(device.destroyFramebuffer(framebuffer));
    EXPECT_TRUE(device.stats().framebuffers == 0);
    // A stale handle is refused, never dereferenced.
    EXPECT_TRUE(!device.destroyFramebuffer(framebuffer));
}

TEST(rhi_null_device_creates_vertex_arrays_only_from_live_buffers) {
    rhi::NullDevice device;
    std::string error;
    const float vertices[] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    rhi::BufferDesc vertexDesc;
    vertexDesc.usage = rhi::BufferUsage::Vertex;
    vertexDesc.bytes = sizeof(vertices);
    vertexDesc.data = vertices;
    const rhi::BufferHandle vbo = device.createBuffer(vertexDesc, &error);
    rhi::BufferDesc indexDesc;
    indexDesc.usage = rhi::BufferUsage::Index;
    indexDesc.bytes = sizeof(uint32_t) * 3;
    const uint32_t indices[] = {0, 1, 2};
    indexDesc.data = indices;
    const rhi::BufferHandle ibo = device.createBuffer(indexDesc, &error);
    EXPECT_TRUE(static_cast<bool>(vbo) && static_cast<bool>(ibo));

    rhi::VertexArrayDesc desc;
    desc.vertexBuffer = vbo;
    desc.indexBuffer = ibo;
    desc.stride = sizeof(float) * 3;
    rhi::VertexArrayDesc empty = desc;
    EXPECT_TRUE(!static_cast<bool>(device.createVertexArray(empty, &error)));  // no attributes

    desc.attributes[desc.attributeCount++] = rhi::VertexAttribute{0, 3, 0};
    const rhi::VertexArrayHandle vao = device.createVertexArray(desc, &error);
    EXPECT_TRUE(static_cast<bool>(vao));
    EXPECT_TRUE(device.stats().vertexArrays == 1);

    // Destroying the buffers first leaves the array unresolvable but never crashes.
    EXPECT_TRUE(device.destroyBuffer(vbo));
    EXPECT_TRUE(device.destroyVertexArray(vao));
    EXPECT_TRUE(device.stats().vertexArrays == 0);
    EXPECT_TRUE(!device.destroyVertexArray(vao));
}

TEST(rhi_cmd_list_binds_and_draws_through_the_device) {
    rhi::NullDevice device;
    std::unique_ptr<rhi::CmdList> commands = device.createCmdList();
    EXPECT_TRUE(commands != nullptr);
    rhi::NullCmdList* nullList = dynamic_cast<rhi::NullCmdList*>(commands.get());
    EXPECT_TRUE(nullList != nullptr);
    std::string error;
    rhi::TextureDesc textureDesc;
    textureDesc.extent = rhi::Extent{8, 8};
    const rhi::TextureHandle texture = device.createTexture(textureDesc, &error);
    rhi::FramebufferDesc framebufferDesc;
    framebufferDesc.extent = rhi::Extent{8, 8};
    framebufferDesc.depth = texture;  // colour is fine for the null backend's bookkeeping
    const rhi::FramebufferHandle framebuffer = device.createFramebuffer(framebufferDesc, &error);

    commands->bindFramebuffer(framebuffer);
    commands->bindTexture(2, texture);
    commands->drawIndexed(rhi::VertexArrayHandle{}, 3, false);
    commands->endPass();
    EXPECT_TRUE(nullList->stats().framebufferBinds == 1);
    EXPECT_TRUE(nullList->stats().textureBinds == 1);
    EXPECT_TRUE(nullList->stats().lastTextureUnit == 2);
    EXPECT_TRUE(nullList->stats().draws == 1);
    EXPECT_TRUE(nullList->stats().endPasses == 1);
}

namespace {
constexpr const char* VERTEX_SOURCE = "void main(){}";
constexpr const char* FRAGMENT_SOURCE = "void main(){}";
}  // namespace


// --- P0.7: the granular command surface the renderer uses instead of gl:: ----------------------

TEST(cmd_list_gl_granular_state_matches_the_calls_it_replaces) {
    GlApi gl;
    burhan_test::installMockGl(&gl);
    burhan_test::MockGl::instance().reset();
    burhan_test::installMockGl(&gl);
    auto commands = rhi::makeGlCmdList(gl);

    commands->setScissor(false);
    commands->setClearColor(0.1f, 0.2f, 0.3f, 1.0f);
    commands->clear(rhi::kClearColor | rhi::kClearDepth);
    commands->setFrontFace(rhi::FrontFace::CounterClockwise);
    commands->setCullEnabled(true);
    commands->setDepthTest(false);
    commands->setDepthWrite(false);
    commands->setCullEnabled(false);
    commands->setDepthWrite(true);
    commands->setDepthTest(true);
    commands->setDepthCompare(rhi::CompareOp::Lequal);
    commands->setCullMode(rhi::CullMode::Back);
    commands->setBlendEnabled(true);
    commands->setBlendFactors(rhi::BlendFactor::SrcAlpha, rhi::BlendFactor::OneMinusSrcAlpha);
    commands->setBlendEnabled(false);

    const std::vector<std::string> expected = {
        "disable:" + std::to_string(gl::kScissorTest),
        "clear:" + std::to_string(gl::kColorBufferBit | gl::kDepthBufferBit),
        "enable:" + std::to_string(gl::kCullFace),
        "disable:" + std::to_string(gl::kDepthTest),
        "depthmask:0",
        "disable:" + std::to_string(gl::kCullFace),
        "depthmask:1",
        "enable:" + std::to_string(gl::kDepthTest),
        "depthfunc:" + std::to_string(gl::kLequal),
        "cull:" + std::to_string(gl::kBack),
        "enable:" + std::to_string(gl::kBlend),
        "disable:" + std::to_string(gl::kBlend),
    };
    const std::vector<std::string>& actual = burhan_test::MockGl::instance().events;
    EXPECT_EQ(expected.size(), actual.size());
    const size_t count = std::min(expected.size(), actual.size());
    for (size_t i = 0; i < count; ++i) {
        if (expected[i] != actual[i]) {
            EXPECT_STREQ(std::string("event ") + std::to_string(i) + ": " + expected[i],
                         std::string(actual[i]));
            break;
        }
    }
    // The blend factors went to the driver, even though the mock does not record them as events.
    EXPECT_TRUE(burhan_test::MockGl::instance().blendFuncCalls == 1);
    EXPECT_TRUE(burhan_test::MockGl::instance().lastBlendSrc == static_cast<int>(gl::kSrcAlpha));
    EXPECT_TRUE(burhan_test::MockGl::instance().lastBlendDst ==
                static_cast<int>(gl::kOneMinusSrcAlpha));
}

TEST(cmd_list_pipeline_state_comparison_covers_blend_factors) {
    rhi::PipelineState a;
    rhi::PipelineState b;
    EXPECT_TRUE(a == b);
    b.blendSrc = rhi::BlendFactor::One;
    EXPECT_TRUE(a != b);
    b = a;
    b.blendDst = rhi::BlendFactor::Zero;
    EXPECT_TRUE(a != b);
}

TEST(gl_device_rejects_an_incomplete_entry_point_table) {
    // Entry-point completeness is now the backend's job, so a Renderer can be built over any device.
    GlApi partial;
    burhan_test::installMockGl(&partial);
    partial.DrawElements = nullptr;
    rhi::GlDevice device(&partial);
    std::string error;
    EXPECT_FALSE(device.initialize(&error));
    EXPECT_TRUE(error.find("glDrawElements") != std::string::npos);
}

// --- P0.2d: shader programs and pipeline objects ---

TEST(rhi_null_backend_validates_shader_programs_like_a_driver) {
    rhi::NullDevice device;
    std::string error;
    rhi::ShaderProgramDesc empty;
    empty.vertexSource = "";
    empty.fragmentSource = "void main(){}";
    EXPECT_TRUE(!static_cast<bool>(device.createShaderProgram(empty, &error)));
    EXPECT_TRUE(error.find("empty") != std::string::npos);

    rhi::ShaderProgramDesc desc;
    desc.vertexSource = "void main(){}";
    desc.fragmentSource = "void main(){}";
    desc.debugName = "test-pass";
    const rhi::ShaderHandle shader = device.createShaderProgram(desc, &error);
    EXPECT_TRUE(static_cast<bool>(shader));
    EXPECT_TRUE(device.stats().shaderPrograms == 1);

    rhi::UniformValue value;
    value.type = rhi::UniformType::Mat4;
    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    value.floats = identity;
    EXPECT_TRUE(device.setUniform(shader, "uLightViewProj", value));

    EXPECT_TRUE(device.destroyShaderProgram(shader));
    EXPECT_TRUE(device.stats().shaderPrograms == 0);
    // Stale handles are refused, and a uniform set on one is a refusal rather than a silent no-op.
    EXPECT_TRUE(!device.destroyShaderProgram(shader));
    EXPECT_TRUE(!device.setUniform(shader, "uLightViewProj", value));
}

TEST(rhi_null_backend_requires_a_live_shader_for_a_pipeline) {
    rhi::NullDevice device;
    std::string error;
    rhi::PipelineDesc desc;
    desc.shader = rhi::ShaderHandle{1234};
    EXPECT_TRUE(!static_cast<bool>(device.createPipeline(desc, &error)));
    EXPECT_TRUE(error.find("stale") != std::string::npos);

    rhi::ShaderProgramDesc program;
    program.vertexSource = "void main(){}";
    program.fragmentSource = "void main(){}";
    desc.shader = device.createShaderProgram(program, &error);
    desc.state.cull = rhi::CullMode::Front;
    desc.state.polygonOffset = true;
    const rhi::PipelineHandle pipeline = device.createPipeline(desc, &error);
    EXPECT_TRUE(static_cast<bool>(pipeline));
    EXPECT_TRUE(device.stats().pipelines == 1);

    std::unique_ptr<rhi::CmdList> commands = device.createCmdList();
    commands->bindPipeline(pipeline);
    rhi::NullCmdList* list = dynamic_cast<rhi::NullCmdList*>(commands.get());
    EXPECT_TRUE(list != nullptr && list->stats().pipelineBinds == 1);

    EXPECT_TRUE(device.destroyPipeline(pipeline));
    EXPECT_TRUE(!device.destroyPipeline(pipeline));
}

TEST(rhi_pipeline_binding_applies_state_then_program) {
    // The GL backend must emit state before UseProgram: that is the order the shadow pass has always
    // used, and the 40-event frame test depends on it. The mock does not record UseProgram, so this
    // asserts the state half exactly.
    GlApi gl;
    burhan_test::installMockGl(&gl);
    burhan_test::MockGl::instance().reset();
    burhan_test::installMockGl(&gl);
    rhi::GlDevice device(&gl);
    std::string error;
    EXPECT_TRUE(device.initialize(&error));

    rhi::ShaderProgramDesc program;
    program.vertexSource = VERTEX_SOURCE;
    program.fragmentSource = FRAGMENT_SOURCE;
    program.debugName = "pipeline-test";
    const rhi::ShaderHandle shader = device.createShaderProgram(program, &error);
    EXPECT_TRUE(static_cast<bool>(shader));
    if (!shader) {
        return;
    }
    rhi::PipelineDesc desc;
    desc.shader = shader;
    desc.state.depthTest = true;
    desc.state.depthWrite = true;
    desc.state.depthCompare = rhi::CompareOp::Less;
    desc.state.cull = rhi::CullMode::Front;
    const rhi::PipelineHandle pipeline = device.createPipeline(desc, &error);
    EXPECT_TRUE(static_cast<bool>(pipeline));
    burhan_test::MockGl::instance().reset();
    device.bindPipeline(pipeline);

    const std::vector<std::string>& events = burhan_test::MockGl::instance().events;
    EXPECT_TRUE(!events.empty());
    if (!events.empty()) {
        EXPECT_STREQ("enable:" + std::to_string(gl::kDepthTest), events[0]);
        EXPECT_STREQ("depthfunc:" + std::to_string(gl::kLess), events[2]);
    }
    device.releaseAll();
}

// --- P1.1: render graph -------------------------------------------------------------------------

namespace {

rhi::GraphResource graphColour(const char* name, bool transient = false) {
    rhi::GraphResource resource;
    resource.name = name;
    resource.format = rhi::Format::Rgba8Unorm;
    resource.extent = rhi::Extent{64, 64};
    resource.transient = transient;
    return resource;
}

}  // namespace

TEST(render_graph_orders_passes_by_declared_dependencies) {
    rhi::NullDevice device;
    rhi::RenderGraph graph(device);
    graph.addResource(graphColour("hdr")).addResource(graphColour("depth"));
    std::vector<std::string> ran;

    // Declared deliberately out of order: the consumer comes first.
    graph.addPass("tonemap", [&ran](rhi::PassContext&) { ran.push_back("tonemap"); }).read("hdr");
    graph.addPass("opaque", [&ran](rhi::PassContext&) { ran.push_back("opaque"); })
        .read("depth")
        .write("hdr");
    graph.addPass("shadow", [&ran](rhi::PassContext&) { ran.push_back("shadow"); }).write("depth");

    std::string error;
    EXPECT_TRUE(graph.compile(&error));
    EXPECT_TRUE(error.empty());
    EXPECT_TRUE(ran.empty());  // compile orders; it does not execute
    auto commands = device.createCmdList();
    EXPECT_TRUE(graph.execute(*commands));

    // shadow must precede opaque (depth), and opaque must precede tonemap (hdr), even though the
    // declaration order was tonemap, opaque, shadow.
    const std::vector<std::string> expected = {"shadow", "opaque", "tonemap"};
    const std::vector<std::string> order = graph.order();
    EXPECT_TRUE(order == expected);
    EXPECT_TRUE(ran == expected);
}

TEST(render_graph_rejects_cycles_unknown_resources_and_duplicate_names) {
    rhi::NullDevice device;
    std::string error;

    rhi::RenderGraph cycle(device);
    cycle.addResource(graphColour("a")).addResource(graphColour("b"));
    cycle.addPass("p1", [](rhi::PassContext&) {}).read("b").write("a");
    cycle.addPass("p2", [](rhi::PassContext&) {}).read("a").write("b");
    EXPECT_FALSE(cycle.compile(&error));
    EXPECT_TRUE(error.find("cycle") != std::string::npos);

    rhi::RenderGraph typo(device);
    typo.addResource(graphColour("hdr"));
    typo.addPass("opaque", [](rhi::PassContext&) {}).write("hddr");
    EXPECT_FALSE(typo.compile(&error));
    EXPECT_TRUE(error.find("hddr") != std::string::npos);

    rhi::RenderGraph duplicate(device);
    duplicate.addResource(graphColour("hdr"));
    duplicate.addPass("opaque", [](rhi::PassContext&) {}).write("hdr");
    duplicate.addPass("opaque", [](rhi::PassContext&) {}).write("hdr");
    EXPECT_FALSE(duplicate.compile(&error));
    EXPECT_TRUE(error.find("duplicate") != std::string::npos);

    // A failed compile cannot execute.
    auto commands = device.createCmdList();
    EXPECT_FALSE(duplicate.execute(*commands));
}

TEST(render_graph_transient_pool_reuses_matching_targets) {
    rhi::NullDevice device;
    rhi::RenderGraph graph(device);
    graph.addResource(graphColour("hdr", true));
    graph.addResource(graphColour("depth", true));

    std::string error;
    const rhi::TextureHandle first = graph.transientTexture("hdr", &error);
    EXPECT_TRUE(static_cast<bool>(first));
    // Same description -> same texture; that is what makes a per-frame graph allocation-free.
    EXPECT_TRUE(graph.transientTexture("hdr") == first);
    EXPECT_TRUE(graph.transientCount() == 1);
    // A different resource gets its own entry even at the same size.
    EXPECT_TRUE(graph.transientTexture("depth") != first);
    EXPECT_TRUE(graph.transientCount() == 2);
    // Imported resources are refused as transients rather than silently created.
    EXPECT_TRUE(!static_cast<bool>(graph.transientTexture("scene.color", &error)));
    EXPECT_TRUE(error.find("not a declared transient") != std::string::npos);

    graph.clearTransients();
    EXPECT_TRUE(graph.transientCount() == 0);
    // The pool can be rebuilt after a resize/clear.
    EXPECT_TRUE(static_cast<bool>(graph.transientTexture("hdr", &error)));
}

TEST(render_graph_preserves_declaration_order_for_independent_passes) {
    rhi::NullDevice device;
    rhi::RenderGraph graph(device);
    graph.addResource(graphColour("a")).addResource(graphColour("b"));
    std::vector<std::string> ran;
    for (const char* name : {"sky", "grid", "overlay"}) {
        graph.addPass(name, [&ran, name](rhi::PassContext&) { ran.push_back(name); })
            .write("a")
            .write("b");
    }
    std::string error;
    EXPECT_TRUE(graph.compile(&error));
    auto commands = device.createCmdList();
    EXPECT_TRUE(graph.execute(*commands));
    const std::vector<std::string> expected = {"sky", "grid", "overlay"};
    EXPECT_TRUE(graph.order() == expected);
    EXPECT_TRUE(ran == expected);
}


TEST(rhi_creates_color_framebuffers_and_rejects_wrong_attachment_types) {
    rhi::NullDevice device;
    std::string error;

    rhi::TextureDesc colorDesc;
    colorDesc.extent = rhi::Extent{32, 32};
    colorDesc.format = rhi::Format::Rgba16f;
    const rhi::TextureHandle color = device.createTexture(colorDesc, &error);
    EXPECT_TRUE(static_cast<bool>(color));

    rhi::TextureDesc depthDesc;
    depthDesc.extent = colorDesc.extent;
    depthDesc.format = rhi::Format::Depth24;
    const rhi::TextureHandle depth = device.createTexture(depthDesc, &error);
    EXPECT_TRUE(static_cast<bool>(depth));

    // Color-only, depth-only and combined targets are all legal.
    rhi::FramebufferDesc desc;
    desc.extent = colorDesc.extent;
    desc.color = color;
    EXPECT_TRUE(static_cast<bool>(device.createFramebuffer(desc, &error)));
    desc.depth = depth;
    const rhi::FramebufferHandle both = device.createFramebuffer(desc, &error);
    EXPECT_TRUE(static_cast<bool>(both));

    // The attachments must be the right kind of format.
    rhi::FramebufferDesc swapped;
    swapped.extent = colorDesc.extent;
    swapped.color = depth;
    EXPECT_FALSE(static_cast<bool>(device.createFramebuffer(swapped, &error)));
    EXPECT_TRUE(error.find("color") != std::string::npos);
    swapped.color = color;
    swapped.depth = color;
    EXPECT_FALSE(static_cast<bool>(device.createFramebuffer(swapped, &error)));
    EXPECT_TRUE(error.find("depth") != std::string::npos);

    rhi::FramebufferDesc empty;
    empty.extent = colorDesc.extent;
    EXPECT_FALSE(static_cast<bool>(device.createFramebuffer(empty, &error)));
    EXPECT_TRUE(static_cast<bool>(both));
}

TEST(rhi_null_backend_binds_uniform_buffer_ranges) {
    rhi::NullDevice device;
    std::string error;
    rhi::ShaderProgramDesc shaderDesc;
    shaderDesc.vertexSource = "void main(){}";
    shaderDesc.fragmentSource = "void main(){}";
    const rhi::ShaderHandle shader = device.createShaderProgram(shaderDesc, &error);
    EXPECT_TRUE(static_cast<bool>(shader));

    rhi::BufferDesc desc;
    desc.usage = rhi::BufferUsage::Uniform;
    desc.bytes = 112;
    desc.dynamic = true;
    const rhi::BufferHandle buffer = device.createBuffer(desc, &error);
    EXPECT_TRUE(static_cast<bool>(buffer));

    // Whole-buffer and sub-range bindings are both accepted, and visible in the call log.
    EXPECT_TRUE(device.bindUniformBuffer(0, buffer, 0, 112));
    EXPECT_TRUE(device.bindUniformBuffer(0, buffer, 16, 64));
    EXPECT_TRUE(device.bindUniformBlock(shader, "FrameBlock", 0));
    bool foundWhole = false;
    bool foundBlock = false;
    for (const auto& call : device.calls()) {
        foundWhole = foundWhole || call.find("bindUniformBuffer 0") != std::string::npos;
        foundBlock = foundBlock || call.find("FrameBlock") != std::string::npos;
    }
    EXPECT_TRUE(foundWhole);
    EXPECT_TRUE(foundBlock);

    // Out-of-range or stale handles are rejected, not clamped.
    EXPECT_FALSE(device.bindUniformBuffer(0, buffer, 64, 64));
    EXPECT_FALSE(device.bindUniformBuffer(0, rhi::BufferHandle{}, 0, 16));
    EXPECT_FALSE(device.bindUniformBlock(rhi::ShaderHandle{}, "FrameBlock", 0));
}

TEST(rhi_uniform_buffer_binding_maps_to_gl_entry_points) {
    GlApi gl;
    burhan_test::installMockGl(&gl);
    rhi::GlDevice device(&gl);
    std::string error;
    EXPECT_TRUE(device.initialize(&error));

    rhi::BufferDesc desc;
    desc.usage = rhi::BufferUsage::Uniform;
    desc.bytes = 112;
    desc.dynamic = true;
    const rhi::BufferHandle buffer = device.createBuffer(desc, &error);
    EXPECT_TRUE(static_cast<bool>(buffer));
    EXPECT_TRUE(device.bindUniformBuffer(3, buffer, 0, 112));
    EXPECT_TRUE(burhan_test::MockGl::instance().bufferBaseBindings == 1);
    EXPECT_TRUE(device.bindUniformBuffer(3, buffer, 16, 32));
    EXPECT_TRUE(burhan_test::MockGl::instance().bufferBaseBindings == 2);

    const bool block = device.bindUniformBlock(rhi::ShaderHandle{}, "FrameBlock", 0);
    EXPECT_FALSE(block);  // no such shader
}

TEST(rhi_msaa_targets_are_created_and_resolved_on_both_backends) {
    // Null backend: multisample framebuffers and resolve are part of the contract.
    rhi::NullDevice device;
    std::string error;
    rhi::TextureDesc color;
    color.extent = {64, 64};
    color.format = rhi::Format::Rgba16f;
    color.renderTarget = true;
    const rhi::TextureHandle colorHandle = device.createTexture(color, &error);
    rhi::TextureDesc depth;
    depth.extent = {64, 64};
    depth.format = rhi::Format::Depth24;
    depth.renderTarget = true;
    const rhi::TextureHandle depthHandle = device.createTexture(depth, &error);
    EXPECT_TRUE(static_cast<bool>(colorHandle));
    EXPECT_TRUE(static_cast<bool>(depthHandle));

    rhi::FramebufferDesc single;
    single.color = colorHandle;
    single.depth = depthHandle;
    single.extent = {64, 64};
    const rhi::FramebufferHandle resolved = device.createFramebuffer(single, &error);
    EXPECT_TRUE(static_cast<bool>(resolved));

    rhi::FramebufferDesc msaa = single;
    msaa.samples = 4;
    const rhi::FramebufferHandle multisampled = device.createFramebuffer(msaa, &error);
    EXPECT_TRUE(static_cast<bool>(multisampled));
    EXPECT_TRUE(device.resolveFramebuffer(multisampled, resolved));
    EXPECT_EQ(1, device.stats().resolves);
    // A single-sample source is refused: resolving it would be a no-op with no meaning.
    EXPECT_FALSE(device.resolveFramebuffer(resolved, multisampled));

    // GL backend: the same contract uses multisample renderbuffer storage + a blit.
    GlApi gl;
    burhan_test::installMockGl(&gl);
    rhi::GlDevice glDevice(&gl);
    EXPECT_TRUE(glDevice.initialize(&error));
    const rhi::TextureHandle glColor = glDevice.createTexture(color, &error);
    const rhi::TextureHandle glDepth = glDevice.createTexture(depth, &error);
    const rhi::FramebufferHandle glResolved = glDevice.createFramebuffer(single, &error);
    const rhi::FramebufferHandle glMsaa = glDevice.createFramebuffer(msaa, &error);
    EXPECT_TRUE(static_cast<bool>(glMsaa));
    EXPECT_EQ(4, burhan_test::MockGl::instance().lastSampleCount);
    EXPECT_TRUE(burhan_test::MockGl::instance().renderbufferStorageMultisampleCalls == 2);
    EXPECT_TRUE(glDevice.resolveFramebuffer(glMsaa, glResolved));
    // colour resolves with linear filtering, depth with nearest: two independent blits.
    EXPECT_EQ(2, burhan_test::MockGl::instance().blitFramebufferCalls);
    (void)glColor;
    (void)glDepth;
}

// ---------------------------------------------------------------------------------------------
// GPU frame timing (P2-BART-2.1)
// ---------------------------------------------------------------------------------------------

namespace {

// Live backend registry. A timer that calls into a backend after it was destroyed is a
// use-after-free; the sanitizer build catches the real access, and this counter makes the same
// mistake visible in a plain build as well.
std::set<const void*> gLiveTimerBackends;
int gTimerCallsAfterDestroy = 0;

// Scripted backend for the backend-neutral timer. A query's result exists only when a test marks
// it ready, which lets each case control availability, disjoint events and creation failures.
class FakeTimerBackend final : public rhi::GpuQueryBackend {
public:
    FakeTimerBackend() { gLiveTimerBackends.insert(this); }
    ~FakeTimerBackend() override { gLiveTimerBackends.erase(this); }
    FakeTimerBackend(const FakeTimerBackend&) = delete;
    FakeTimerBackend& operator=(const FakeTimerBackend&) = delete;

    bool createQuery(uint32_t* id) override {
        guard();
        if (failCreateAfter >= 0 && created >= failCreateAfter) {
            *id = 0;
            return false;
        }
        *id = next++;
        ++created;
        return true;
    }
    void destroyQuery(uint32_t) override {
        guard();
        ++destroyed;
    }
    void beginElapsed(uint32_t) override {
        guard();
        ++begins;
    }
    void endElapsed() override {
        guard();
        ++ends;
    }
    bool resultAvailable(uint32_t id) override {
        guard();
        ++availabilityPolls;
        return ready.count(id) != 0;
    }
    uint64_t result(uint32_t id) override {
        guard();
        ++resultReads;
        if (ready.count(id) == 0) {
            ++resultsWithoutAvailability;
            return 0;
        }
        return ready[id];
    }
    bool takeDisjoint() override {
        guard();
        ++disjointChecks;
        const bool value = disjoint;
        disjoint = false;
        return value;
    }

    int failCreateAfter = -1;
    uint32_t next = 1;
    int created = 0;
    int destroyed = 0;
    int begins = 0;
    int ends = 0;
    int availabilityPolls = 0;
    int resultReads = 0;
    int resultsWithoutAvailability = 0;
    int disjointChecks = 0;
    std::map<uint32_t, uint64_t> ready;
    bool disjoint = false;

private:
    void guard() {
        if (gLiveTimerBackends.count(this) == 0) {
            ++gTimerCallsAfterDestroy;
        }
    }
};

constexpr uint64_t kOneMs = 1000000;

}  // namespace

TEST(gpu_timer_is_unsupported_without_a_backend) {
    rhi::GpuFrameTimer timer;
    EXPECT_FALSE(timer.initialize(nullptr, 4, "none"));
    EXPECT_FALSE(timer.capability().supported());
    EXPECT_STREQ(std::string("no GPU query backend"), std::string(timer.capability().reason));
    EXPECT_FALSE(timer.begin(1));
    timer.poll();
    timer.end();
    EXPECT_TRUE(timer.latest().status == rhi::GpuTimingStatus::Unsupported);
    EXPECT_TRUE(timer.latest().milliseconds() < 0.0);
}

TEST(gpu_timer_partial_creation_failure_destroys_what_it_created) {
    FakeTimerBackend backend;
    backend.failCreateAfter = 1;  // first query succeeds, second fails
    rhi::GpuFrameTimer timer;
    EXPECT_FALSE(timer.initialize(&backend, 4, "EXT_disjoint_timer_query"));
    EXPECT_EQ(1, backend.created);
    EXPECT_EQ(1, backend.destroyed);
    EXPECT_FALSE(timer.capability().supported());
    EXPECT_STREQ(std::string("query object creation failed"), std::string(timer.capability().reason));
}

TEST(gpu_timer_publishes_valid_only_after_the_disjoint_check_confirms_it) {
    FakeTimerBackend backend;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&backend, 4, "EXT_disjoint_timer_query"));
    EXPECT_TRUE(timer.begin(1));
    timer.end();
    backend.ready[1] = static_cast<uint64_t>(2.5 * kOneMs);

    timer.poll();  // harvest: the result is read, but not yet trusted
    EXPECT_TRUE(timer.latest().status == rhi::GpuTimingStatus::Pending);
    timer.poll();  // the next disjoint check confirms the provisional result
    EXPECT_TRUE(timer.latest().status == rhi::GpuTimingStatus::Valid);
    EXPECT_EQ(1, static_cast<int>(timer.latest().frameIndex));
    EXPECT_NEAR(2.5, timer.latest().milliseconds(), 1e-9);
}

TEST(gpu_timer_never_reads_a_result_that_is_not_yet_available) {
    FakeTimerBackend backend;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&backend, 4, "EXT_disjoint_timer_query"));
    EXPECT_TRUE(timer.begin(1));
    timer.end();
    for (int poll = 0; poll < 5; ++poll) {
        timer.poll();
    }
    EXPECT_EQ(0, backend.resultReads);
    EXPECT_EQ(0, backend.resultsWithoutAvailability);
    EXPECT_TRUE(backend.availabilityPolls > 0);
    EXPECT_TRUE(timer.latest().status == rhi::GpuTimingStatus::Pending);
}

TEST(gpu_timer_rejects_zero_and_implausible_durations) {
    FakeTimerBackend backend;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&backend, 4, "EXT_disjoint_timer_query"));
    EXPECT_TRUE(timer.begin(1));
    timer.end();
    backend.ready[1] = 0;
    timer.poll();
    timer.poll();
    EXPECT_TRUE(timer.latest().status == rhi::GpuTimingStatus::Invalid);
    EXPECT_EQ(-1, static_cast<int>(timer.latest().milliseconds()));

    EXPECT_TRUE(timer.begin(2));
    timer.end();
    backend.ready[1] = rhi::kMaxPlausibleGpuNanoseconds + 1;
    timer.poll();
    timer.poll();
    EXPECT_TRUE(timer.latest().status == rhi::GpuTimingStatus::Invalid);
    EXPECT_EQ(0, static_cast<int>(timer.stats().valid));
    EXPECT_EQ(2, static_cast<int>(timer.stats().invalid));
}

TEST(gpu_timer_disjoint_while_pending_discards_the_sample_unread) {
    FakeTimerBackend backend;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&backend, 4, "EXT_disjoint_timer_query"));
    EXPECT_TRUE(timer.begin(1));
    timer.end();
    backend.ready[1] = kOneMs;  // available, but the GPU was disjoint, so it must not be read
    backend.disjoint = true;
    timer.poll();
    EXPECT_TRUE(timer.latest().status == rhi::GpuTimingStatus::Disjoint);
    EXPECT_EQ(0, backend.resultReads);
    EXPECT_EQ(1, static_cast<int>(timer.stats().disjoint));
    EXPECT_EQ(1, static_cast<int>(timer.stats().disjointEvents));
    EXPECT_TRUE(timer.latest().milliseconds() < 0.0);
}

TEST(gpu_timer_disjoint_after_a_read_invalidates_the_provisional_result) {
    FakeTimerBackend backend;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&backend, 4, "EXT_disjoint_timer_query"));
    EXPECT_TRUE(timer.begin(1));
    timer.end();
    backend.ready[1] = 3 * kOneMs;
    timer.poll();  // read into the provisional state
    EXPECT_EQ(1, backend.resultReads);
    backend.disjoint = true;  // the event lands between the read and its confirmation
    timer.poll();
    EXPECT_TRUE(timer.latest().status == rhi::GpuTimingStatus::Disjoint);
    EXPECT_TRUE(timer.latest().milliseconds() < 0.0);
}

TEST(gpu_timer_ring_exhaustion_counts_untimed_frames_without_blocking) {
    FakeTimerBackend backend;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&backend, 2, "EXT_disjoint_timer_query"));
    EXPECT_TRUE(timer.begin(1));
    timer.end();
    EXPECT_TRUE(timer.begin(2));
    timer.end();
    // Both slots are still waiting for results that never arrive. The third frame is not timed, and
    // the call returns at once rather than waiting for the GPU.
    EXPECT_FALSE(timer.begin(3));
    EXPECT_EQ(1, static_cast<int>(timer.stats().framesUntimed));
    EXPECT_EQ(2, timer.stats().inFlight);
    EXPECT_EQ(2, timer.stats().maxInFlight);
    EXPECT_EQ(2, backend.begins);
}

TEST(gpu_timer_rejects_a_second_begin_while_a_frame_is_open) {
    FakeTimerBackend backend;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&backend, 4, "EXT_disjoint_timer_query"));
    EXPECT_TRUE(timer.begin(1));
    EXPECT_FALSE(timer.begin(2));  // one TIME_ELAPSED query may be active at a time
    EXPECT_EQ(1, static_cast<int>(timer.stats().framesUntimed));
    EXPECT_EQ(1, backend.begins);
    timer.end();
    EXPECT_TRUE(timer.begin(3));
    EXPECT_EQ(2, backend.begins);
}

TEST(gpu_timer_keeps_the_newest_frame_when_completions_arrive_out_of_order) {
    FakeTimerBackend backend;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&backend, 4, "EXT_disjoint_timer_query"));
    EXPECT_TRUE(timer.begin(1));
    timer.end();
    EXPECT_TRUE(timer.begin(2));
    timer.end();
    backend.ready[2] = 4 * kOneMs;  // frame 2 finishes first
    timer.poll();
    timer.poll();
    EXPECT_EQ(2, static_cast<int>(timer.latest().frameIndex));
    backend.ready[1] = 9 * kOneMs;  // frame 1 finishes late
    timer.poll();
    timer.poll();
    EXPECT_EQ(2, static_cast<int>(timer.latest().frameIndex));
    EXPECT_NEAR(4.0, timer.latest().milliseconds(), 1e-9);
}

TEST(gpu_timer_disjoint_before_the_first_frame_is_not_attributed_to_it) {
    FakeTimerBackend backend;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&backend, 4, "EXT_disjoint_timer_query"));
    backend.disjoint = true;  // happened while nothing was timed
    EXPECT_TRUE(timer.begin(1));
    EXPECT_EQ(1, static_cast<int>(timer.stats().disjointEvents));
    timer.end();
    backend.ready[1] = 5 * kOneMs;
    timer.poll();
    timer.poll();
    EXPECT_TRUE(timer.latest().status == rhi::GpuTimingStatus::Valid);
    EXPECT_EQ(0, static_cast<int>(timer.stats().disjoint));
}

TEST(gpu_timer_shutdown_with_an_open_frame_ends_it_and_releases_every_query) {
    FakeTimerBackend backend;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&backend, 4, "EXT_disjoint_timer_query"));
    EXPECT_TRUE(timer.begin(1));
    timer.shutdown();
    EXPECT_EQ(1, backend.ends);
    EXPECT_EQ(4, backend.destroyed);
    EXPECT_FALSE(timer.frameOpen());
    EXPECT_FALSE(timer.capability().supported());
    EXPECT_FALSE(timer.begin(2));
    timer.shutdown();  // idempotent
    EXPECT_EQ(4, backend.destroyed);
}

TEST(gpu_timer_mark_unsupported_records_the_specific_cause) {
    rhi::GpuFrameTimer timer;
    timer.markUnsupported("GL_EXT_disjoint_timer_query not advertised");
    EXPECT_FALSE(timer.capability().supported());
    EXPECT_STREQ(std::string("GL_EXT_disjoint_timer_query not advertised"),
                 std::string(timer.capability().reason));
    EXPECT_FALSE(timer.begin(1));
}

TEST(gpu_extension_token_match_is_exact_not_a_substring) {
    EXPECT_FALSE(rhi::hasExtensionToken("GL_EXT_disjoint_timer_query_webgl2 GL_OES_x",
                                        "GL_EXT_disjoint_timer_query"));
    EXPECT_TRUE(rhi::hasExtensionToken("GL_OES_x GL_EXT_disjoint_timer_query",
                                       "GL_EXT_disjoint_timer_query"));
    EXPECT_TRUE(rhi::hasExtensionToken("GL_EXT_disjoint_timer_query\nGL_OES_x",
                                       "GL_EXT_disjoint_timer_query"));
    EXPECT_FALSE(rhi::hasExtensionToken("", "GL_EXT_disjoint_timer_query"));
}

TEST(gl_timer_probe_enables_timing_only_when_every_precondition_holds) {
    struct Scenario {
        bool advertise;
        bool table;
        int counterBits;
        bool createFails;
        bool expectSupported;
        const char* expectedReason;
    };
    const Scenario scenarios[] = {
        {false, false, 36, false, false, "GL_EXT_disjoint_timer_query not advertised"},
        {true, false, 36, false, false, "GL_EXT_disjoint_timer_query entry points missing"},
        {true, true, 0, false, false, "TIME_ELAPSED reports zero query counter bits"},
        {true, true, 36, true, false, "query object creation failed"},
        {true, true, 36, false, true, ""},
    };
    for (const Scenario& scenario : scenarios) {
        GlApi gl;
        burhan_test::installMockGl(&gl);
        if (scenario.table) {
            burhan_test::installMockTimerQuery(&gl);
        }
        burhan_test::MockGl::instance().extensions =
            scenario.advertise ? "GL_OES_texture_float GL_EXT_disjoint_timer_query" : "GL_OES_texture_float";
        burhan_test::MockGl::instance().timerCounterBits = scenario.counterBits;
        burhan_test::MockGl::instance().timerCreateFails = scenario.createFails;

        rhi::GlDevice device(&gl);
        std::string error;
        // Startup never depends on the timer: every scenario initializes.
        EXPECT_TRUE(device.initialize(&error));
        const rhi::GpuTimingCapability& capability = device.gpuFrameTimer()->capability();
        EXPECT_EQ(scenario.expectSupported, capability.supported());
        EXPECT_EQ(scenario.expectSupported, device.capabilities().gpuTiming);
        if (!scenario.expectSupported) {
            EXPECT_STREQ(std::string(scenario.expectedReason), std::string(capability.reason));
        } else {
            EXPECT_STREQ(std::string("EXT_disjoint_timer_query"), std::string(capability.mechanism));
        }
    }
}

TEST(gl_optional_timer_table_never_changes_the_required_result) {
    // Required table from the normal loader, timer table absent: the device is complete and starts.
    GlApi gl;
    EXPECT_TRUE(burhan::loadGlApi(&gl, burhan_test::mockGlProcLoader));
    EXPECT_TRUE(gl.complete());
    EXPECT_FALSE(gl.timerQuery.complete());
    burhan_test::installMockGl(&gl);
    rhi::GlDevice device(&gl);
    std::string error;
    EXPECT_TRUE(device.initialize(&error));
    EXPECT_FALSE(device.capabilities().gpuTiming);

    // The timer table resolves on its own, under the EXT-suffixed names.
    GlApi timerOnly;
    EXPECT_TRUE(burhan::loadGlTimerQueryApi(&timerOnly, burhan_test::mockTimerProcLoader));
    EXPECT_TRUE(timerOnly.timerQuery.complete());
    EXPECT_FALSE(timerOnly.complete());  // the required table is still empty here
}

// ---- P2-BART-2.1 lifecycle hardening (audit of repeated init, partial init and teardown) ----------

namespace {

// Enables the timer through the mock GL exactly as a real driver would advertise it. Must run
// after installMockGl, which resets the mock state.
void enableMockTimerDriver(GlApi* gl) {
    burhan_test::installMockTimerQuery(gl);
    burhan_test::MockGl::instance().extensions = "GL_OES_texture_float GL_EXT_disjoint_timer_query";
    burhan_test::MockGl::instance().timerCounterBits = 36;
}

}  // namespace

TEST(gl_device_repeated_initialize_is_rejected_and_keeps_the_timer_intact) {
    // The lifecycle defect this guards against: a second initialize() on the same device used to
    // replace the timer backend while GpuFrameTimer still pointed at the old one, so the next
    // shutdown called into freed memory. The contract is now single-init: the second call fails
    // without touching GL or the timer.
    GlApi gl;
    burhan_test::installMockGl(&gl);
    enableMockTimerDriver(&gl);
    rhi::GlDevice device(&gl);
    std::string error;
    EXPECT_TRUE(device.initialize(&error));
    EXPECT_TRUE(device.capabilities().gpuTiming);
    const int created = burhan_test::MockGl::instance().timerQueriesCreated;

    std::string second;
    EXPECT_FALSE(device.initialize(&second));
    EXPECT_TRUE(second.find("already initialized") != std::string::npos);
    EXPECT_EQ(created, burhan_test::MockGl::instance().timerQueriesCreated);
    EXPECT_EQ(0, burhan_test::MockGl::instance().timerQueriesDeleted);
    EXPECT_TRUE(device.capabilities().gpuTiming);

    // The original timer is still the live one and still records frames.
    rhi::GpuFrameTimer* timer = device.gpuFrameTimer();
    EXPECT_TRUE(timer->capability().supported());
    EXPECT_TRUE(timer->begin(1));
    timer->end();
    EXPECT_EQ(1, burhan_test::MockGl::instance().timerBegins);
    EXPECT_EQ(1, burhan_test::MockGl::instance().timerEnds);
}

TEST(gl_device_destruction_with_a_pending_query_deletes_every_query_once) {
    GlApi gl;
    burhan_test::installMockGl(&gl);
    enableMockTimerDriver(&gl);
    {
        rhi::GlDevice device(&gl);
        std::string error;
        EXPECT_TRUE(device.initialize(&error));
        rhi::GpuFrameTimer* timer = device.gpuFrameTimer();
        EXPECT_TRUE(timer->begin(7));
        timer->end();  // query is now pending, not yet read
    }
    // Teardown ends nothing that is already closed, and deletes all ring slots exactly once.
    EXPECT_EQ(rhi::kGpuTimerSlots, burhan_test::MockGl::instance().timerQueriesCreated);
    EXPECT_EQ(rhi::kGpuTimerSlots, burhan_test::MockGl::instance().timerQueriesDeleted);
}

TEST(gl_device_destruction_with_an_open_query_ends_it_before_deleting) {
    GlApi gl;
    burhan_test::installMockGl(&gl);
    enableMockTimerDriver(&gl);
    {
        rhi::GlDevice device(&gl);
        std::string error;
        EXPECT_TRUE(device.initialize(&error));
        EXPECT_TRUE(device.gpuFrameTimer()->begin(3));  // deliberately not ended
    }
    EXPECT_EQ(1, burhan_test::MockGl::instance().timerEnds);
    EXPECT_EQ(rhi::kGpuTimerSlots, burhan_test::MockGl::instance().timerQueriesDeleted);
}

TEST(gl_device_partial_timer_creation_is_rolled_back_and_safe_to_destroy) {
    // The driver can create only two of the four query objects. Startup must still succeed with
    // timing off, the two created objects must be deleted exactly once, and destruction must not
    // delete anything else.
    GlApi gl;
    burhan_test::installMockGl(&gl);
    enableMockTimerDriver(&gl);
    burhan_test::MockGl::instance().timerCreateLimit = 2;
    {
        rhi::GlDevice device(&gl);
        std::string error;
        EXPECT_TRUE(device.initialize(&error));
        EXPECT_FALSE(device.capabilities().gpuTiming);
        EXPECT_FALSE(device.gpuFrameTimer()->capability().supported());
        EXPECT_STREQ(std::string("query object creation failed"),
                     std::string(device.gpuFrameTimer()->capability().reason));
        EXPECT_EQ(2, burhan_test::MockGl::instance().timerQueriesCreated);
        EXPECT_EQ(2, burhan_test::MockGl::instance().timerQueriesDeleted);
        EXPECT_FALSE(device.gpuFrameTimer()->begin(1));
    }
    EXPECT_EQ(2, burhan_test::MockGl::instance().timerQueriesDeleted);
}

TEST(gl_device_destruction_after_a_failed_timer_probe_touches_no_timer_objects) {
    GlApi gl;
    burhan_test::installMockGl(&gl);
    enableMockTimerDriver(&gl);
    burhan_test::MockGl::instance().timerCreateFails = true;
    {
        rhi::GlDevice device(&gl);
        std::string error;
        EXPECT_TRUE(device.initialize(&error));
        EXPECT_FALSE(device.capabilities().gpuTiming);
    }
    EXPECT_EQ(0, burhan_test::MockGl::instance().timerQueriesCreated);
    EXPECT_EQ(0, burhan_test::MockGl::instance().timerQueriesDeleted);
    EXPECT_EQ(0, burhan_test::MockGl::instance().timerBegins);
}

TEST(gl_device_failed_initialize_can_be_retried_once_the_table_is_complete) {
    // A failed required-table check must leave the device retryable: no timer state, no
    // initialized flag, and a second attempt with a complete table succeeds.
    GlApi gl;
    burhan_test::installMockGl(&gl);
    enableMockTimerDriver(&gl);
    const auto savedFinish = gl.Finish;
    gl.Finish = nullptr;
    rhi::GlDevice device(&gl);
    std::string error;
    EXPECT_FALSE(device.initialize(&error));
    EXPECT_FALSE(device.gpuFrameTimer()->capability().supported());
    EXPECT_EQ(0, burhan_test::MockGl::instance().timerQueriesCreated);

    gl.Finish = savedFinish;
    EXPECT_TRUE(device.initialize(&error));
    EXPECT_TRUE(device.capabilities().gpuTiming);
}

TEST(gpu_timer_backend_replacement_ends_and_releases_the_previous_backend_first) {
    // Replacing a live timer's backend must not touch the old backend after the new one is in use:
    // the open frame ends, every old query is deleted, and the new backend starts clean.
    gTimerCallsAfterDestroy = 0;
    FakeTimerBackend first;
    FakeTimerBackend second;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&first, 4, "EXT_disjoint_timer_query"));
    EXPECT_TRUE(timer.begin(1));
    EXPECT_TRUE(timer.initialize(&second, 4, "EXT_disjoint_timer_query"));
    EXPECT_EQ(1, first.ends);
    EXPECT_EQ(4, first.destroyed);
    EXPECT_EQ(4, second.created);
    EXPECT_EQ(0, second.destroyed);
    EXPECT_FALSE(timer.frameOpen());
    EXPECT_TRUE(timer.begin(2));
    timer.end();
    EXPECT_EQ(1, second.begins);
    timer.shutdown();
    EXPECT_EQ(4, second.destroyed);
    EXPECT_EQ(0, gTimerCallsAfterDestroy);
}

TEST(gpu_timer_shutdown_with_several_pending_queries_releases_each_once) {
    FakeTimerBackend backend;
    rhi::GpuFrameTimer timer;
    EXPECT_TRUE(timer.initialize(&backend, 4, "EXT_disjoint_timer_query"));
    for (uint64_t frame = 1; frame <= 3; ++frame) {
        EXPECT_TRUE(timer.begin(frame));
        timer.end();
    }
    EXPECT_EQ(0, backend.resultReads);  // nothing was ready, so nothing was read
    timer.shutdown();
    EXPECT_EQ(4, backend.destroyed);
    EXPECT_EQ(0, backend.resultReads);
    timer.shutdown();
    EXPECT_EQ(4, backend.destroyed);
}
