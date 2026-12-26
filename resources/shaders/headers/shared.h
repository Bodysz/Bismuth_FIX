/*
    This header file is shared between the shaders and
    the actual c++ source code of the mod.

    The 'GLSL' macro variable is only present in the
    shader code and can be used to disinguish
*/

#ifdef __cplusplus
#pragma once

#include <common.hpp>

#define CREATE_ALIGNED_STRUCT(Name_, Base_, Align_) \
    struct alignas(Align_) Name_ : public Base_ { \
        Name_() = default; \
        Name_(const Base_& v) : Base_(v) {} \
    };

CREATE_ALIGNED_STRUCT(std430vec2, glm::vec2, 8)
CREATE_ALIGNED_STRUCT(std430vec4, glm::vec4, 16)
CREATE_ALIGNED_STRUCT(std430uvec4, glm::uvec4, 16)
CREATE_ALIGNED_STRUCT(std430mat2, glm::mat2, 8)

// Set the correct std430 alignments
#define vec2 std430vec2
#define vec4 std430vec4
#define uvec4 std430uvec4
#define mat2 std430mat2
#define uint unsigned int

struct alignas(4) RGBA {
    u8 r, g, b, a;

    auto operator<=>(const RGBA&) const = default;
};

#define UNIFORM_BUFFER(_BINDING) struct
#define STORAGE_BUFFER(_BINDING) struct
#define FIXED_OR_UNSIZED(D) D

#else // GLSL

#define RGBA uint

const float PI = 3.1415926535897932384626433832795;

mat2 rotationMatrix(float angleInRadians) {
    float s = sin(angleInRadians);
    float c = cos(angleInRadians);

    return mat2(
         c, s,
        -s, c
    );
}

#define UNIFORM_BUFFER(BindingId_) layout (std140, binding = BindingId_) uniform
#define STORAGE_BUFFER(BindingId_) layout (std430, binding = BindingId_) buffer
// Some drivers only accept these qualifiers in front of 'buffer'
#define READONLY_BUFFER(BindingId_) layout (std430, binding = BindingId_) readonly restrict buffer
#define WRITEONLY_BUFFER(BindingId_) layout (std430, binding = BindingId_) writeonly restrict buffer
#define FIXED_OR_UNSIZED(D)

#endif // GLSL

#include "hsv.h"

////////////////////////////////////////////////////
//// UNIFORM BUFFERS AND SHADER STORAGE BUFFERS ////
////////////////////////////////////////////////////

#define COLOR_CHANNEL_BUFFER_BINDING    0
#define GROUP_STATE_BUFFER_BINDING      1
#define OBJECT_INFO_BUFFER_BINDING      2
#define GAME_STATE_BUFFER_BINDING       3
#define DRAW_ENTRY_BUFFER_BINDING       4
#define SPRITE_BUFFER_BINDING           5
#define OBJECT_INSTANCE_BUFFER_BINDING  6
#define CHUNK_BUFFER_BINDING            7
#define DRAW_COMMAND_BUFFER_BINDING     8
#define VISIBLE_SPRITE_BUFFER_BINDING   9
#define CULLED_TRIANGLE_BUFFER_BINDING  10
#define PULSE_ENTRY_BUFFER_BINDING      11
#define OBJECT_STATE_BUFFER_BINDING     12
#define LIVE_PART_BUFFER_BINDING        13
#define AREA_EFFECT_BUFFER_BINDING      14
#define AREA_CURVE_BUFFER_BINDING       15
// Uniform buffers have binding points of their own, so this one is still free
#define AREA_CLUSTER_BUFFER_BINDING     3

// Only used to find the visible chunks, so these can share the binding points above
#define CHUNK_PART_BUFFER_BINDING       4
#define CHUNK_DISPATCH_BUFFER_BINDING   5

// Same for these, they are only used while drawing
#define SPRITE_FRAME_BUFFER_BINDING     0
#define MESH_VERTEX_BUFFER_BINDING      1
#define LIVE_VERTEX_BUFFER_BINDING      2

// Only used while the level loads
#define PIXEL_BUFFER_BINDING            0
#define PIXEL_GROUP_SIZE                8

/*
    This is the structure of the draw command to
    be executed by glMultiDrawArraysIndirect
*/
struct DrawCommand {
    uint count;
    uint instanceCount;
    uint first;
    uint baseInstance;
};

// Same as above but for glDispatchComputeIndirect
struct DispatchCommand {
    uint groupCountX;
    uint groupCountY;
    uint groupCountZ;
    // Not a part of the command, this is how many chunks there are
    uint chunkCount;
};

#include "spriteBuffers.h"

#if defined(__cplusplus) || defined(CULLING_SHADER)
#include "colorChannelBuffer.h"
#include "groupStateBuffer.h"
#include "objectInfoBuffer.h"
#include "gameStateBuffer.h"
#include "pulseEntryBuffer.h"
#include "areaEffectBuffer.h"
#endif

#ifdef __cplusplus
// Remove the changed alignments
#undef vec2
#undef vec4
#undef uvec4
#undef mat2
#undef uint
#undef UNIFORM_BUFFER
#undef STORAGE_BUFFER
#undef FIXED_OR_UNSIZED
#endif
