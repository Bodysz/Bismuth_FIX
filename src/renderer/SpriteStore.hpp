#pragma once

#include <Geode/Geode.hpp>
#include <common.hpp>
#include <array>
#include <bit>
#include <bitset>
#include <map>
#include <optional>
#include <unordered_map>
#include "ArrivalOrder.hpp"
#include "BatchNodeTable.hpp"
#include "Buffer.hpp"
#include "GroupManager.hpp"
#include "LiveSprites.hpp"
#include "SpriteOutlines.hpp"
#include "SyncedAnimation.hpp"
#include "../../resources/shaders/headers/shared.h"

using ChannelSet = std::bitset<COLOR_CHANNEL_COUNT>;

/*
    This holds every sprite in the level. Everything in here is
    sent to the GPU once when the level loads. After that, the
    GPU figures out by itself which sprites have to be drawn.
*/
class SpriteStore {
public:
    struct ChunkRange {
        u32 start = 0;
        u32 count = 0;
    };

    // What a sprite was made from
    struct Source {
        GameObject* object = nullptr;
        // Images of animated objects are used by more than one object, so they don't have this
        cocos2d::CCSprite* sprite = nullptr;
        bool isAnimated = false;
    };

    struct DrawnSprite {
        Source source;
        Sprite sprite;
        VisibleSprite visible;
        u8 node;
        // For the ones that are still updated by the game, everything above is empty
        std::optional<u32> liveQuad;
    };

    SpriteStore(PlayLayer* layer, BatchNodeTable& nodeTable, GroupManager& groupManager, LiveSprites& liveSprites);

    // Makes adding this many objects faster
    void reserve(u32 objectCount);

    /*
        Adds an object that is entirely drawn by the GPU, 'area' comes from AreaEffects.
        The object has the same color as 'colorOwner', or its own one if there is none.
        Objects with a 'portalColor' turn white as long as its bit is set.
    */
    void addObject(
        GameObject* object,
        GroupCombinationIndex groupCombination,
        u32 area = 0,
        GameObject* colorOwner = nullptr,
        u32 portalColor = 0
    );

    // Adds an object that is still updated by the game
    void addLiveObject(GameObject* object);

    /*
        Puts all the sprites in the right order. Which batch node an object
        is in depends on whether its color channels are blending or not.
        Only the channels in 'variableChannels' are allowed to change after this.
    */
    void sortSprites(const ChannelSet& blendingChannels, const ChannelSet& variableChannels);

    // Has to be done once before sorting, while all the objects are still in their sections
    void findArrivals(const ChannelSet& blendingChannels, const ChannelSet& variableChannels);

    // Returns true if the sprites aren't in the right order anymore because of it
    bool finishAttempt(float screenRight);

    void createBuffers();

    /*
        Whether the level is big enough for it to be worth finding the visible
        chunks first. In smaller levels, going through all of them is faster.
    */
    inline bool hasChunkCulling() const { return chunkCulling; }

    // Finds the chunks that could have something on screen, 'chunkCulling.comp' has to be in use
    void dispatchChunkCulling();

    // Finds the sprites that are on screen, 'objectCulling.comp' has to be in use
    void dispatchCulling();

    void bindForDrawing();

    void bindDrawCommands();

    inline ChunkRange getChunkRange(u8 node) const {
        return node < chunkRanges.size() ? chunkRanges[node] : ChunkRange {};
    }

    inline u32 getChunkCount() const { return chunks.size(); }
    inline u32 getSpriteCount() const { return spriteTriangleCounts.size(); }
    inline u32 getObjectCount() const { return instanceCount; }
    inline u32 getLiveObjectCount() const { return liveObjectCount; }

    // Goes through every object the shader has a number for, only works before the sprites are sorted
    template <typename Function>
    void forEachInstance(Function function) const {
        u32 instance = 0;
        for (usize i = 0; i < gameObjects.size(); i++) {
            if (!objects[i].isLive)
                function(gameObjects[i], instance++);
        }
    }

    // Makes the functions below work, the game has to keep all the objects for this
    inline void keepSources() { hasSources = true; }

    // Returns null if the sprite is not drawn by the GPU
    const Source* getSource(cocos2d::CCSprite* sprite) const;

    // The number the shader knows an object by
    std::optional<u32> getInstance(GameObject* object) const;

    // Waits for the GPU to find out what it has drawn, from the back to the front
    std::vector<DrawnSprite> readDrawnSprites();

    // Returns false if the level is too big to be drawn
    inline bool isValid() const { return valid; }

private:
    struct SpriteRange {
        u32 start = 0;
        u32 count = 0;
    };

    // Everything that is needed to find the place of an object in the draw order
    struct SortedObject {
        glm::vec2 startPosition = { 0.0f, 0.0f };
        u32 groupAndRadius = 0;
        i32 uniqueID = 0;
        i32 zOrder = 0;
        i16 zLayer = 0;
        u8 parentMode = 0;
        bool isLive = false;
        bool hasColorSprite = false;
        bool isColorSpriteInFront = false;
        bool neverBlends = false;
        u16 baseChannel = 0;
        u16 detailChannel = 0;
        // The number the color sprite gets while it's a sprite of its own, zero if that's not known
        u32 arrival = 0;

        SpriteRange glow;
        SpriteRange main;
        // The color sprite as a part of the object
        SpriteRange detail;
        // The color sprite as a sprite of its own
        SpriteRange separateDetail;

        // Only for live objects
        cocos2d::CCSprite* object = nullptr;
        cocos2d::CCSprite* glowSprite = nullptr;
        cocos2d::CCSprite* colorSprite = nullptr;
        u32 quadCount = 0;
        u32 detailQuadCount = 0;
    };

    enum class Root {
        MAIN,
        DETAIL,
        GLOW
    };

    struct TreeState {
        Root root = Root::MAIN;
        u32 depth = 0;
        // Has the rotation of the object applied to it
        bool isSpinning = false;
        cocos2d::CCPoint pivot = { 0.0f, 0.0f };
    };

    /*
        Everything that only depends on the image of a sprite.
        Levels have a lot of sprites but only a couple hundred images.
    */
    struct Shape {
        SpriteRange mesh;
        u32 frame = 0;
        // Vertices can be outside of the sprite, but only above it
        float height = 1.0f;
    };

    struct ShapeKey {
        cocos2d::CCTexture2D* texture;
        std::array<float, 4> rect;
        // How far the upper corners have been moved down
        std::array<float, 2> cut;
        u32 isCut;
        u32 isRotated;

        bool operator==(const ShapeKey&) const = default;
    };

    /*
        The images of an animated object. These are the same for all
        objects of the same kind, no matter how they are transformed.
    */
    struct ImageSet {
        // Every sprite of the object has all of its images next to each other
        u32 start = 0;
        std::vector<u8> triangleCounts;
        // The area that is covered by all the images together
        glm::vec2 low  = { 0.0f, 0.0f };
        glm::vec2 high = { 0.0f, 0.0f };
    };

    // Only works for types without any padding
    struct WordHash {
        template <typename T>
        usize operator()(const T& value) const noexcept {
            static_assert(sizeof(T) % sizeof(u32) == 0);

            u64 hash = 0xcbf29ce484222325;
            for (u32 word : std::bit_cast<std::array<u32, sizeof(T) / sizeof(u32)>>(value))
                hash = (hash ^ word) * 0x100000001b3;

            hash = (hash ^ (hash >> 29)) * 0xbf58476d1ce4e5b9;
            return hash ^ (hash >> 32);
        }
    };

    struct PendingEntry {
        u64 key;
        DrawEntry entry;
        u32 triangleCount;
    };

    struct PendingPart {
        glm::vec2 low;
        glm::vec2 high;
        u32 groupAndRadius;
        // Only for live entries
        u32 livePart;
    };

    void addTree(
        GameObject* object,
        cocos2d::CCSprite* sprite,
        const cocos2d::CCAffineTransform& transform,
        const TreeState& state
    );

    void addSprite(
        GameObject* object,
        cocos2d::CCSprite* sprite,
        const cocos2d::CCAffineTransform& transform,
        const TreeState& state
    );

    // Adds all the sprites of an object the way it looks at the moment
    void addRoots(GameObject* object, SortedObject& sorted);

    // Makes all the sprites after 'spriteStart' go through their images
    void animateSprites(EnhancedGameObject* object, const SyncedAnimation& animation, u32 spriteStart);

    ImageSet createImageSet(EnhancedGameObject* object, const SyncedAnimation& animation, u32 spriteStart);

    SpriteRange addRoot(GameObject* object, cocos2d::CCSprite* sprite, Root root, bool isSpinning = false);

    static SortedObject createSortedObject(GameObject* object);

    void sortObject(const SortedObject& object, const ChannelSet& blendingChannels, const ChannelSet& variableChannels);

    void addEntries(const SortedObject& object, const SpriteRange& range, u8 node, i32 zOrder, u32 arrival, u32 order, u32 mask);

    void addLiveEntry(
        const SortedObject& object,
        cocos2d::CCSprite* sprite,
        u8 node,
        i32 zOrder,
        u32 arrival,
        u32 order,
        u32 quadCount
    );

    // The indices of the pending entries, sorted by their keys
    std::vector<u32> getSortedOrder() const;

    // Makes the area of the last chunk big enough for the entry
    void addToChunkParts(const DrawEntry& entry);

    void finishChunkParts();

    u32 getObjectInfo(GameObject* object, GameObject* colorOwner, u32 portalColor);

    const Shape& getShape(cocos2d::CCSprite* sprite);

    SpriteRange getMesh(cocos2d::CCSprite* sprite);

    SpriteRange addQuadMesh(float topLeft, float topRight);

    u32 getFrame(cocos2d::CCSprite* sprite, u32 meshStart);

private:
    PlayLayer* layer;
    BatchNodeTable& nodeTable;
    GroupManager& groupManager;
    LiveSprites& liveSprites;

    SpriteOutlines outlines;
    bool enableSpriteMeshes;
    bool valid = true;
    u32 instanceCount = 0;
    u32 liveObjectCount = 0;

    std::vector<SortedObject> objects;
    // Same as above, but only until the arrivals are known
    std::vector<GameObject*> gameObjects;
    ArrivalOrder arrivalOrder;
    u32 sortedArrivalStart = 0;
    bool hasSeparateSprites = false;

    std::vector<Sprite> sprites;
    std::vector<u8> spriteTriangleCounts;
    // These are only for debugging
    std::vector<Source> sources;
    std::unordered_map<cocos2d::CCSprite*, u32> sourceIndices;
    std::unordered_map<GameObject*, u32> instanceIndices;
    bool hasSources = false;

    std::vector<ObjectInstance> instances;
    std::vector<ObjectState> objectStates;
    std::vector<ObjectInfo> objectInfos;
    std::vector<SpriteFrame> frames;
    std::vector<glm::vec4> meshVertices;

    std::unordered_map<ObjectInfo, u32, WordHash> objectInfoIndices;
    std::unordered_map<ShapeKey, Shape, WordHash> shapes;
    // Objects of the same kind are often next to each other
    u32 lastObjectInfo = 0;
    ShapeKey lastShapeKey = {};
    const Shape* lastShape = nullptr;

    std::map<std::array<float, 7>, u32> frameIndices;
    std::map<std::pair<float, float>, SpriteRange> cutMeshes;

    std::map<std::vector<u32>, ImageSet> imageSets;
    std::vector<u32> imageSetKey;

    // Distance from the center of the current object to its furthest point
    glm::mat2 currentTransform;
    float currentRadius = 0.0f;
    // Area covered by the current object before it is transformed
    glm::vec2 currentLow  = { 0.0f, 0.0f };
    glm::vec2 currentHigh = { 0.0f, 0.0f };

    std::vector<PendingEntry> pendingEntries;
    std::vector<DrawEntry> entries;
    std::vector<Chunk> chunks;
    std::vector<ChunkPart> chunkParts;
    std::vector<ChunkRange> chunkRanges;
    u32 triangleCount = 0;

    bool chunkCulling = false;

    // The parts of the last chunk
    std::vector<PendingPart> pendingParts;
    // The part of every group combination, anything that is not a part of the chunk can be outdated
    std::vector<u32> pendingPartIndices;

    UPtr<Buffer> spriteBuffer = nullptr;
    UPtr<Buffer> instanceBuffer = nullptr;
    UPtr<Buffer> objectInfoBuffer = nullptr;
    UPtr<Buffer> frameBuffer = nullptr;
    UPtr<Buffer> meshVertexBuffer = nullptr;
    UPtr<Buffer> objectStateBuffer = nullptr;

    // These have to be made again when the sprites get sorted again
    UPtr<Buffer> entryBuffer = nullptr;
    UPtr<Buffer> chunkBuffer = nullptr;
    UPtr<Buffer> chunkPartBuffer = nullptr;
    UPtr<Buffer> chunkDispatchBuffer = nullptr;
    UPtr<Buffer> drawCommandBuffer = nullptr;
    UPtr<Buffer> visibleSpriteBuffer = nullptr;
    UPtr<Buffer> culledTriangleBuffer = nullptr;
};
