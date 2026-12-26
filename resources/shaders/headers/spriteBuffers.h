// Number of draw entries handled by a single work group
#define CHUNK_SIZE 256

/*
    One sprite at one place in the draw order. The entries are
    sorted once when the level loads and never change after that,
    except when a color channel starts blending unexpectedly.
*/
struct DrawEntry {
    vec2 startPosition;
    // Group combination in the low 20 bits, culling radius in the high 12 bits
    uint groupAndRadius;
    // Sprite index in the low 27 bits (or live part index), followed by 4 bits
    // that tell with which blending states the entry is shown
    uint spriteAndMask;
};

#define DRAW_ENTRY_GROUP_BITS   20
#define DRAW_ENTRY_GROUP_MASK   0xfffffu
#define DRAW_ENTRY_NEVER_CULL   0xfffu
#define DRAW_ENTRY_RADIUS_STEP  2.0
#define DRAW_ENTRY_SPRITE_BITS  27
#define DRAW_ENTRY_SPRITE_MASK  0x7ffffffu
#define DRAW_ENTRY_ALWAYS_SHOWN 0xfu
#define DRAW_ENTRY_IS_LIVE      0x80000000u

/*
    A sprite in the space of its object. The object itself
    is centered around zero and is not rotated nor scaled.
*/
struct Sprite {
    vec2 origin;
    vec2 right;
    vec2 up;
    // The point the sprite turns around, only for rotating objects
    vec2 pivot;
    uint frame;
    uint instance;
    uint flags;
    RGBA staticColor;
};

// Where the color of a sprite comes from
#define SPRITE_COLOR_BASE    0u
#define SPRITE_COLOR_DETAIL  1u
#define SPRITE_COLOR_GLOW    2u
#define SPRITE_COLOR_LIGHTER 3u
#define SPRITE_COLOR_STATIC  4u

// Where the opacity of a sprite comes from
#define SPRITE_OPACITY_BASE   0u
#define SPRITE_OPACITY_DETAIL 1u
#define SPRITE_OPACITY_GLOW   2u
#define SPRITE_OPACITY_CHILD  3u
#define SPRITE_OPACITY_STATIC 4u

#define SPRITE_FLAGS_COLOR(F)     ((F) & 0x7u)
#define SPRITE_FLAGS_OPACITY(F)   (((F) >> 3) & 0x7u)
#define SPRITE_FLAGS_SPIN(F)      (((F) >> 6) & 0x3u)
#define SPRITE_FLAGS_TRIANGLES(F) (((F) >> 8) & 0xffu)
#define SPRITE_FLAGS_PACK(Color_, Opacity_, Spin_, Triangles_) \
    ((Color_) | ((Opacity_) << 3) | ((Spin_) << 6) | ((Triangles_) << 8))

/*
    Animated sprites don't have an image of their own. All of their images are
    regular sprites in the same buffer, starting from the one in 'frame'. The origin
    is used for how long an image is shown and which one to start with instead.
*/
#define SPRITE_FLAG_IS_ANIMATED     0x10000u
#define SPRITE_FLAG_IS_REVERSED     0x20000u
#define SPRITE_FLAGS_IMAGE_COUNT(F) ((F) >> 20)
#define SPRITE_IMAGE_COUNT_SHIFT    20
#define SPRITE_MAX_IMAGE_COUNT      255

/*
    The part of a sprite sheet that is shown by a sprite
    together with the mesh it is cut out with.
*/
struct SpriteFrame {
    vec2 uvOrigin;
    vec2 uvRight;
    vec2 uvUp;
    uint meshStart;
    uint _unused;
};

/*
    A range of entries that share a single draw command
*/
struct Chunk {
    uint entryStart;
    uint entryCount;
    uint triangleStart;
    uint partStart;
    // Always visible if this is zero
    uint partCount;
    // Has nothing to do with this chunk, all of these together
    // are the list of chunks that could have something on screen
    uint visibleChunk;
};

// Number of chunks that are looked at by a single work group
#define CHUNK_CULLING_GROUP_SIZE 64

/*
    The area that is covered by all the entries of a chunk with the same
    group combination. Live entries have a part of their own instead.
*/
struct ChunkPart {
    vec2 center;
    // Half of the width in the low 16 bits and half of the height above that
    uint extent;
    // Same as in the entries, together with the biggest radius of all of them
    uint groupAndRadius;
};

// Going through more parts than this takes longer than just doing the whole chunk
#define CHUNK_PART_LIMIT        32
#define CHUNK_PART_EXTENT_STEP  4.0
#define CHUNK_PART_MAX_WIDTH    0xffffu
#define CHUNK_PART_MAX_HEIGHT   0x7fffu
#define CHUNK_PART_MARGIN       1.0
// The rest of 'extent' is the index of the live part
#define CHUNK_PART_IS_LIVE      0x80000000u

/*
    The outcome of the culling shader for a sprite that is on screen
*/
struct VisibleSprite {
    mat2 transform;
    vec2 position;
    uint color;
    uint sprite;
};

// A culled triangle is either a triangle of a visible sprite or half of a live quad
#define CULLED_TRIANGLE_IS_LIVE 0x80000000u

/*
    The quads of an object that is still being updated by the game
*/
struct LivePart {
    uint quadStart;
    uint quadCount;
};

// Same layout as cocos2d::ccV3F_C4B_T2F
struct LiveVertex {
    float x, y, z;
    uint color;
    float u, v;
};
