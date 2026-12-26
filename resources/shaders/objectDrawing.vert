#extension GL_ARB_shading_language_include:require

#include "shared.h"

//// VARIABLES TO BE TRANSFERED TO THE FRAGMENT SHADER ////
out vec2 t_texCoord;
out vec4 t_color;

uniform mat4 u_mvp;

// If not negative, the quads starting from this one are drawn directly
uniform int u_directQuadStart;

READONLY_BUFFER(SPRITE_BUFFER_BINDING) SpriteBuffer {
    Sprite u_sprites[];
};

READONLY_BUFFER(VISIBLE_SPRITE_BUFFER_BINDING) VisibleSpriteBuffer {
    VisibleSprite u_visibleSprites[];
};

READONLY_BUFFER(CULLED_TRIANGLE_BUFFER_BINDING) CulledTriangleBuffer {
    uint u_culledTriangles[];
};

READONLY_BUFFER(SPRITE_FRAME_BUFFER_BINDING) SpriteFrameBuffer {
    SpriteFrame u_spriteFrames[];
};

// Position in the sprite, followed by the position in the sprite sheet
READONLY_BUFFER(MESH_VERTEX_BUFFER_BINDING) MeshVertexBuffer {
    vec4 u_meshVertices[];
};

READONLY_BUFFER(LIVE_VERTEX_BUFFER_BINDING) LiveVertexBuffer {
    LiveVertex u_liveVertices[];
};

void drawLiveQuad(uint triangle, uint corner) {
    // The corners are ordered like this: top left, bottom left, top right, bottom right
    uint quadCorner = (triangle & 1u) == 0u ? corner : 3u - corner;

    LiveVertex vertex = u_liveVertices[(triangle >> 1) * 4u + quadCorner];

    gl_Position = u_mvp * vec4(vertex.x, vertex.y, vertex.z, 1.0);
    t_color     = unpackUnorm4x8(vertex.color);
    t_texCoord  = vec2(vertex.u, vertex.v);
}

void main() {
    uint corner = uint(gl_VertexID) % 3u;

    if (u_directQuadStart >= 0) {
        drawLiveQuad(uint(u_directQuadStart) * 2u + uint(gl_VertexID) / 3u, corner);
        return;
    }

    uint triangle = u_culledTriangles[gl_VertexID / 3];

    if ((triangle & CULLED_TRIANGLE_IS_LIVE) != 0u) {
        drawLiveQuad(triangle & ~CULLED_TRIANGLE_IS_LIVE, corner);
        return;
    }

    VisibleSprite visible = u_visibleSprites[triangle >> 8];
    Sprite sprite         = u_sprites[visible.sprite];
    SpriteFrame frame     = u_spriteFrames[sprite.frame];
    vec4 meshVertex       = u_meshVertices[frame.meshStart + (triangle & 0xffu) * 3u + corner];

    vec2 position = sprite.origin + sprite.right * meshVertex.x + sprite.up * meshVertex.y;

    gl_Position = u_mvp * vec4(visible.transform * position + visible.position, 0.0, 1.0);
    t_color     = unpackUnorm4x8(visible.color);
    t_texCoord  = frame.uvOrigin + frame.uvRight * meshVertex.z + frame.uvUp * meshVertex.w;
}
