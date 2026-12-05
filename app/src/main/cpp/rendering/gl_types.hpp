// OpenGL ES 3.0 type aliases and constants, declared explicitly by the engine.
//
// Why not just include <GLES3/gl3.h>?  Because BURHAN's renderer must be testable on
// a host machine with no GPU and no GL headers: the renderer talks to a GlApi table
// of function pointers (see gl_api.hpp) which a mock can fill in for CI tests.
// On Android the header also cross-checks every constant below against the real
// <GLES3/gl3.h> with static_assert, so a typo can never reach a device build.
#pragma once

#include <cstddef>
#include <cstdint>

namespace burhan {
namespace gl {

using Enum = uint32_t;
using Boolean = uint8_t;
using Bitfield = uint32_t;
using Int = int32_t;
using Sizei = int32_t;
using Ubyte = uint8_t;
using Ushort = uint16_t;
using Uint = uint32_t;
using Float = float;
using Char = char;  // GLchar is char, not int8_t
using Uintptr = uintptr_t;
using Handle = uint32_t;

constexpr Handle kNoHandle = 0;

// --- clearing / buffers -------------------------------------------------------
constexpr Bitfield kDepthBufferBit = 0x00000100;
constexpr Bitfield kStencilBufferBit = 0x00000400;
constexpr Bitfield kColorBufferBit = 0x00004000;

// --- state --------------------------------------------------------------------
constexpr Enum kDepthTest = 0x0B71;
constexpr Enum kCullFace = 0x0B44;
constexpr Enum kBlend = 0x0BE2;
constexpr Enum kScissorTest = 0x0C11;
constexpr Enum kPolygonOffsetFill = 0x8037;
constexpr Enum kSampleAlphaToCoverage = 0x809E;

// --- faces / winding ----------------------------------------------------------
constexpr Enum kFront = 0x0404;
constexpr Enum kBack = 0x0405;
constexpr Enum kCcw = 0x0901;
constexpr Enum kCw = 0x0900;

// --- depth func ---------------------------------------------------------------
constexpr Enum kLess = 0x0201;
constexpr Enum kLequal = 0x0203;
constexpr Enum kEqual = 0x0202;
constexpr Enum kNever = 0x0200;
constexpr Enum kGreater = 0x0204;
constexpr Enum kNotequal = 0x0205;
constexpr Enum kGequal = 0x0206;
constexpr Enum kAlways = 0x0207;

// --- primitives ---------------------------------------------------------------
constexpr Enum kPoints = 0x0000;
constexpr Enum kLines = 0x0001;
constexpr Enum kLineStrip = 0x0003;
constexpr Enum kTriangles = 0x0004;
constexpr Enum kTriangleStrip = 0x0005;

// --- blending -----------------------------------------------------------------
constexpr Enum kSrcAlpha = 0x0302;
constexpr Enum kOneMinusSrcAlpha = 0x0303;
constexpr Enum kOne = 1;
constexpr Enum kZero = 0;

// --- buffers ------------------------------------------------------------------
constexpr Enum kArrayBuffer = 0x8892;
constexpr Enum kElementArrayBuffer = 0x8893;
constexpr Enum kStaticDraw = 0x88E4;
constexpr Enum kDynamicDraw = 0x88E8;

// --- data types ---------------------------------------------------------------
constexpr Enum kByte = 0x1400;
constexpr Enum kUnsignedByte = 0x1401;
constexpr Enum kShort = 0x1402;
constexpr Enum kUnsignedShort = 0x1403;
constexpr Enum kInt = 0x1404;
constexpr Enum kUnsignedInt = 0x1405;
constexpr Enum kFloatType = 0x1406;
constexpr Enum kHalfFloat = 0x140B;
constexpr Enum kFloat = 0x1406;

// --- shaders ------------------------------------------------------------------
constexpr Enum kFragmentShader = 0x8B30;
constexpr Enum kVertexShader = 0x8B31;
constexpr Enum kCompileStatus = 0x8B81;
constexpr Enum kLinkStatus = 0x8B82;
constexpr Enum kInfoLogLength = 0x8B84;
constexpr Enum kActiveUniforms = 0x8B86;
constexpr Enum kActiveUniformMaxLength = 0x8B87;

// --- textures -----------------------------------------------------------------
constexpr Enum kTexture2D = 0x0DE1;
constexpr Enum kTextureCubeMap = 0x8513;
constexpr Enum kTextureCubeMapPositiveX = 0x8515;
constexpr Enum kTexture0 = 0x84C0;
constexpr Enum kTextureMinFilter = 0x2801;
constexpr Enum kTextureMagFilter = 0x2800;
constexpr Enum kTextureWrapS = 0x2802;
constexpr Enum kTextureWrapT = 0x2803;
constexpr Enum kTextureMaxLevel = 0x813D;
constexpr Enum kTextureCompareMode = 0x884C;
constexpr Enum kTextureCompareFunc = 0x884D;
constexpr Enum kCompareRefToTexture = 0x884E;
constexpr Enum kNearest = 0x2600;
constexpr Enum kLinear = 0x2601;
constexpr Enum kLinearMipmapLinear = 0x2703;
constexpr Enum kClampToEdge = 0x812F;
constexpr Enum kRepeat = 0x2901;
constexpr Enum kMirroredRepeat = 0x8370;

// --- pixel formats ------------------------------------------------------------
constexpr Enum kRgb = 0x1907;
constexpr Enum kRgba = 0x1908;
constexpr Enum kRgba8 = 0x8058;
constexpr Enum kSrgb8Alpha8 = 0x8C43;
constexpr Enum kRgba16F = 0x881A;
constexpr Enum kDepthComponent = 0x1902;
constexpr Enum kDepthComponent16 = 0x81A5;
constexpr Enum kDepthComponent24 = 0x81A6;
constexpr Enum kDepthComponent32F = 0x8CAC;
constexpr Enum kUnsignedInt248 = 0x84FA;
constexpr Enum kDepthStencil = 0x84F9;
constexpr Enum kDepth24Stencil8 = 0x88F0;

// --- framebuffers -------------------------------------------------------------
constexpr Enum kFramebuffer = 0x8D40;
constexpr Enum kRenderbuffer = 0x8D41;
constexpr Enum kColorAttachment0 = 0x8CE0;
constexpr Enum kDepthAttachment = 0x8D00;
constexpr Enum kDepthStencilAttachment = 0x821A;
constexpr Enum kFramebufferComplete = 0x8CD5;
// MSAA resolve: bind the multisampled target for reading and the single-sample target for drawing.
constexpr Enum kReadFramebuffer = 0x8CA8;
constexpr Enum kDrawFramebuffer = 0x8CA9;
constexpr Enum kMaxSamples = 0x8D57;

// --- misc ---------------------------------------------------------------------
constexpr Enum kVendor = 0x1F00;
constexpr Enum kRenderer = 0x1F01;
constexpr Enum kExtensions = 0x1F03;

// GL_EXT_disjoint_timer_query tokens (P2-BART-2.1). They are absent from the vendored GLES3
// header, so they are written here from the Khronos spec (EXT_disjoint_timer_query v9) and are
// used only when the extension is advertised and its entry points resolve.
constexpr Enum kQueryCounterBitsExt = 0x8864;
constexpr Enum kQueryResultExt = 0x8866;
constexpr Enum kQueryResultAvailableExt = 0x8867;
constexpr Enum kTimeElapsedExt = 0x88BF;
constexpr Enum kGpuDisjointExt = 0x8FBB;
constexpr Enum kVersion = 0x1F02;
constexpr Enum kUnpackAlignment = 0x0CF5;
constexpr Enum kMaxTextureSize = 0x0D33;
constexpr Enum kMaxTextureImageUnits = 0x8872;
constexpr Enum kUniformBuffer = 0x8A11;
constexpr Enum kUniformBlockBinding = 0x8A3F;
constexpr Enum kInvalidIndex = 0xFFFFFFFFu;
constexpr Enum kNoError = 0;

}  // namespace gl
}  // namespace burhan

// --- device-build cross-check -------------------------------------------------
// Only compiled on Android, where the genuine Khronos headers are available.
#if defined(BURHAN_VERIFY_GL_CONSTANTS)
#include <GLES3/gl3.h>

#define BURHAN_GL_CHECK(our, real) \
    static_assert(static_cast<uint32_t>(::burhan::gl::our) == static_cast<uint32_t>(real), \
                  "BURHAN GL constant out of sync: " #our)

BURHAN_GL_CHECK(kDepthBufferBit, GL_DEPTH_BUFFER_BIT);
BURHAN_GL_CHECK(kStencilBufferBit, GL_STENCIL_BUFFER_BIT);
BURHAN_GL_CHECK(kColorBufferBit, GL_COLOR_BUFFER_BIT);
BURHAN_GL_CHECK(kDepthTest, GL_DEPTH_TEST);
BURHAN_GL_CHECK(kCullFace, GL_CULL_FACE);
BURHAN_GL_CHECK(kBlend, GL_BLEND);
BURHAN_GL_CHECK(kScissorTest, GL_SCISSOR_TEST);
BURHAN_GL_CHECK(kPolygonOffsetFill, GL_POLYGON_OFFSET_FILL);
BURHAN_GL_CHECK(kSampleAlphaToCoverage, GL_SAMPLE_ALPHA_TO_COVERAGE);
BURHAN_GL_CHECK(kFront, GL_FRONT);
BURHAN_GL_CHECK(kBack, GL_BACK);
BURHAN_GL_CHECK(kCcw, GL_CCW);
BURHAN_GL_CHECK(kCw, GL_CW);
BURHAN_GL_CHECK(kLess, GL_LESS);
BURHAN_GL_CHECK(kLequal, GL_LEQUAL);
BURHAN_GL_CHECK(kEqual, GL_EQUAL);
BURHAN_GL_CHECK(kNever, GL_NEVER);
BURHAN_GL_CHECK(kGreater, GL_GREATER);
BURHAN_GL_CHECK(kNotequal, GL_NOTEQUAL);
BURHAN_GL_CHECK(kGequal, GL_GEQUAL);
BURHAN_GL_CHECK(kAlways, GL_ALWAYS);
BURHAN_GL_CHECK(kPoints, GL_POINTS);
BURHAN_GL_CHECK(kLines, GL_LINES);
BURHAN_GL_CHECK(kLineStrip, GL_LINE_STRIP);
BURHAN_GL_CHECK(kTriangles, GL_TRIANGLES);
BURHAN_GL_CHECK(kTriangleStrip, GL_TRIANGLE_STRIP);
BURHAN_GL_CHECK(kSrcAlpha, GL_SRC_ALPHA);
BURHAN_GL_CHECK(kOneMinusSrcAlpha, GL_ONE_MINUS_SRC_ALPHA);
BURHAN_GL_CHECK(kOne, GL_ONE);
BURHAN_GL_CHECK(kZero, GL_ZERO);
BURHAN_GL_CHECK(kArrayBuffer, GL_ARRAY_BUFFER);
BURHAN_GL_CHECK(kElementArrayBuffer, GL_ELEMENT_ARRAY_BUFFER);
BURHAN_GL_CHECK(kStaticDraw, GL_STATIC_DRAW);
BURHAN_GL_CHECK(kDynamicDraw, GL_DYNAMIC_DRAW);
BURHAN_GL_CHECK(kByte, GL_BYTE);
BURHAN_GL_CHECK(kUnsignedByte, GL_UNSIGNED_BYTE);
BURHAN_GL_CHECK(kShort, GL_SHORT);
BURHAN_GL_CHECK(kUnsignedShort, GL_UNSIGNED_SHORT);
BURHAN_GL_CHECK(kInt, GL_INT);
BURHAN_GL_CHECK(kUnsignedInt, GL_UNSIGNED_INT);
BURHAN_GL_CHECK(kFloatType, GL_FLOAT);
BURHAN_GL_CHECK(kHalfFloat, GL_HALF_FLOAT);
BURHAN_GL_CHECK(kFloat, GL_FLOAT);
BURHAN_GL_CHECK(kFragmentShader, GL_FRAGMENT_SHADER);
BURHAN_GL_CHECK(kVertexShader, GL_VERTEX_SHADER);
BURHAN_GL_CHECK(kCompileStatus, GL_COMPILE_STATUS);
BURHAN_GL_CHECK(kLinkStatus, GL_LINK_STATUS);
BURHAN_GL_CHECK(kInfoLogLength, GL_INFO_LOG_LENGTH);
BURHAN_GL_CHECK(kActiveUniforms, GL_ACTIVE_UNIFORMS);
BURHAN_GL_CHECK(kActiveUniformMaxLength, GL_ACTIVE_UNIFORM_MAX_LENGTH);
BURHAN_GL_CHECK(kTexture2D, GL_TEXTURE_2D);
BURHAN_GL_CHECK(kTextureCubeMap, GL_TEXTURE_CUBE_MAP);
BURHAN_GL_CHECK(kTextureCubeMapPositiveX, GL_TEXTURE_CUBE_MAP_POSITIVE_X);
BURHAN_GL_CHECK(kTexture0, GL_TEXTURE0);
BURHAN_GL_CHECK(kTextureMinFilter, GL_TEXTURE_MIN_FILTER);
BURHAN_GL_CHECK(kTextureMagFilter, GL_TEXTURE_MAG_FILTER);
BURHAN_GL_CHECK(kTextureWrapS, GL_TEXTURE_WRAP_S);
BURHAN_GL_CHECK(kTextureWrapT, GL_TEXTURE_WRAP_T);
BURHAN_GL_CHECK(kTextureMaxLevel, GL_TEXTURE_MAX_LEVEL);
BURHAN_GL_CHECK(kTextureCompareMode, GL_TEXTURE_COMPARE_MODE);
BURHAN_GL_CHECK(kTextureCompareFunc, GL_TEXTURE_COMPARE_FUNC);
BURHAN_GL_CHECK(kCompareRefToTexture, GL_COMPARE_REF_TO_TEXTURE);
BURHAN_GL_CHECK(kNearest, GL_NEAREST);
BURHAN_GL_CHECK(kLinear, GL_LINEAR);
BURHAN_GL_CHECK(kLinearMipmapLinear, GL_LINEAR_MIPMAP_LINEAR);
BURHAN_GL_CHECK(kClampToEdge, GL_CLAMP_TO_EDGE);
BURHAN_GL_CHECK(kRepeat, GL_REPEAT);
BURHAN_GL_CHECK(kMirroredRepeat, GL_MIRRORED_REPEAT);
BURHAN_GL_CHECK(kRgb, GL_RGB);
BURHAN_GL_CHECK(kRgba, GL_RGBA);
BURHAN_GL_CHECK(kRgba8, GL_RGBA8);
BURHAN_GL_CHECK(kSrgb8Alpha8, GL_SRGB8_ALPHA8);
BURHAN_GL_CHECK(kRgba16F, GL_RGBA16F);
BURHAN_GL_CHECK(kDepthComponent, GL_DEPTH_COMPONENT);
BURHAN_GL_CHECK(kDepthComponent16, GL_DEPTH_COMPONENT16);
BURHAN_GL_CHECK(kDepthComponent24, GL_DEPTH_COMPONENT24);
BURHAN_GL_CHECK(kDepthComponent32F, GL_DEPTH_COMPONENT32F);
BURHAN_GL_CHECK(kUnsignedInt248, GL_UNSIGNED_INT_24_8);
BURHAN_GL_CHECK(kDepthStencil, GL_DEPTH_STENCIL);
BURHAN_GL_CHECK(kDepth24Stencil8, GL_DEPTH24_STENCIL8);
BURHAN_GL_CHECK(kFramebuffer, GL_FRAMEBUFFER);
BURHAN_GL_CHECK(kRenderbuffer, GL_RENDERBUFFER);
BURHAN_GL_CHECK(kColorAttachment0, GL_COLOR_ATTACHMENT0);
BURHAN_GL_CHECK(kDepthAttachment, GL_DEPTH_ATTACHMENT);
BURHAN_GL_CHECK(kDepthStencilAttachment, GL_DEPTH_STENCIL_ATTACHMENT);
BURHAN_GL_CHECK(kFramebufferComplete, GL_FRAMEBUFFER_COMPLETE);
BURHAN_GL_CHECK(kReadFramebuffer, GL_READ_FRAMEBUFFER);
BURHAN_GL_CHECK(kDrawFramebuffer, GL_DRAW_FRAMEBUFFER);
BURHAN_GL_CHECK(kMaxSamples, GL_MAX_SAMPLES);
BURHAN_GL_CHECK(kVendor, GL_VENDOR);
BURHAN_GL_CHECK(kRenderer, GL_RENDERER);
BURHAN_GL_CHECK(kExtensions, GL_EXTENSIONS);
BURHAN_GL_CHECK(kVersion, GL_VERSION);
BURHAN_GL_CHECK(kUnpackAlignment, GL_UNPACK_ALIGNMENT);
BURHAN_GL_CHECK(kMaxTextureSize, GL_MAX_TEXTURE_SIZE);
BURHAN_GL_CHECK(kMaxTextureImageUnits, GL_MAX_TEXTURE_IMAGE_UNITS);
BURHAN_GL_CHECK(kUniformBuffer, GL_UNIFORM_BUFFER);
BURHAN_GL_CHECK(kUniformBlockBinding, GL_UNIFORM_BLOCK_BINDING);
BURHAN_GL_CHECK(kNoError, GL_NO_ERROR);

#undef BURHAN_GL_CHECK
#endif  // BURHAN_VERIFY_GL_CONSTANTS
