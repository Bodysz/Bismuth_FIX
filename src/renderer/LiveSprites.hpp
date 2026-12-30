#pragma once

#include <common.hpp>
#include <unordered_map>
#include <unordered_set>
#include "Buffer.hpp"
#include "BatchNodeTable.hpp"
#include "../../resources/shaders/headers/shared.h"

/*
    Some objects are too special to be handled by the GPU. The game
    keeps on updating these. Their sprites are fetched from the batch
    nodes of the game every frame and drawn between all the others.
*/
class LiveSprites {
public:
    struct QuadRange {
        u32 start = 0;
        u32 count = 0;
    };

    /*
        Reserves a place in the draw order for a sprite
        that could show up in the specified batch node.
    */
    u32 addPart(cocos2d::CCSprite* sprite, u8 node, u32 quadCapacity);

    // Sprites that are added by the game but should not be drawn
    void ignoreSprite(cocos2d::CCSprite* sprite);

    void clearParts();

    void createBuffers();

    // Fetches the sprites the game wants to be drawn
    void update(const std::vector<cocos2d::CCSpriteBatchNode*>& nodes);

    void bindForCulling();

    void bindForDrawing();

    // Everything in the batch node that doesn't have a place reserved
    inline QuadRange getRemainingQuads(u8 node) const {
        return node < remainingQuads.size() ? remainingQuads[node] : QuadRange {};
    }

    inline u32 getQuadCount() const { return quads.size(); }

    // Whether the GPU already draws this one
    inline bool isIgnored(cocos2d::CCSprite* sprite) const { return ignoredSprites.contains(sprite); }

    // The child of the batch node a quad belongs to, only known if there are ignored sprites
    inline cocos2d::CCSprite* getOwner(u32 quad) const { return quad < owners.size() ? owners[quad] : nullptr; }

    static void appendQuads(cocos2d::CCSprite* sprite, std::vector<cocos2d::ccV3F_C4B_T2F_Quad>& quads);

private:
    struct PartInfo {
        u32 index;
        u32 quadCapacity;
    };

    static inline u64 getKey(cocos2d::CCNode* sprite, u8 node) {
        return ((u64)sprite << 8) | node;
    }

    // Uploads the parts that are not the same as in the previous frame
    void uploadParts();

private:
    std::unordered_map<u64, PartInfo> partInfos;
    std::unordered_set<cocos2d::CCNode*> ignoredSprites;

    std::vector<LivePart> parts;
    // The ones that had something in them
    std::vector<u32> filledParts;
    std::vector<u32> previousParts;
    bool hasUploadedParts = false;

    std::vector<cocos2d::ccV3F_C4B_T2F_Quad> quads;
    std::vector<cocos2d::ccV3F_C4B_T2F_Quad> nodeQuads;
    std::vector<QuadRange> remainingQuads;

    // These are only for debugging
    std::vector<cocos2d::CCSprite*> owners;
    std::vector<cocos2d::CCSprite*> nodeOwners;

    UPtr<Buffer> partBuffer = nullptr;
    UPtr<Buffer> quadBuffer = nullptr;
};
