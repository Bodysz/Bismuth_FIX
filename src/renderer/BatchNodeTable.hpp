#pragma once

#include <common.hpp>
#include <unordered_map>
#include <unordered_set>

// Glow sprites all go in here
#define PARENT_MODE_GLOW 5

/*
    Every batch node of the game that objects can be a part of,
    without the ones that are used for UI objects.

    The renderer has a node of its own for every one of them.
*/
class BatchNodeTable {
public:
    static constexpr u8 NONE = 0xff;

    explicit BatchNodeTable(GJBaseGameLayer* layer);

    // Returns 'NONE' if objects here don't end up in a batch node
    u8 find(i32 zLayer, bool blending, i32 parentMode);

    inline const std::vector<cocos2d::CCSpriteBatchNode*>& getNodes() const { return nodes; }

private:
    u8 addNode(cocos2d::CCNode* node);

private:
    GJBaseGameLayer* layer;
    std::vector<cocos2d::CCSpriteBatchNode*> nodes;
    std::unordered_map<u32, u8> lookup;
    std::unordered_set<cocos2d::CCNode*> existingNodes;
};
