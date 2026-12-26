#include "BatchNodeTable.hpp"

using namespace geode::prelude;

#define PARENT_MODE_COUNT 9

BatchNodeTable::BatchNodeTable(GJBaseGameLayer* layer)
    : layer(layer)
{
    for (auto node : CCArrayExt<CCNode*, false>(layer->m_objectLayer->getChildren()))
        existingNodes.insert(node);

    // This makes sure that all the nodes are known, even the ones that
    // are only used by things that get added while playing.
    for (i32 zLayer = (i32)ZLayer::B5 - 1; zLayer <= (i32)ZLayer::T4 + 2; zLayer++) {
        for (i32 parentMode = 0; parentMode < PARENT_MODE_COUNT; parentMode++) {
            find(zLayer, false, parentMode);
            find(zLayer, true,  parentMode);
        }
    }
}

u8 BatchNodeTable::find(i32 zLayer, bool blending, i32 parentMode) {
    u32 key = ((u32)(u16)zLayer << 16) | ((u32)(u8)parentMode << 1) | (blending ? 1 : 0);

    auto it = lookup.find(key);
    if (it != lookup.end())
        return it->second;

    u8 index = addNode(layer->parentForZLayer(zLayer, blending, parentMode, 0));
    lookup[key] = index;
    return index;
}

u8 BatchNodeTable::addNode(CCNode* node) {
    // Some of the layers never get created. What the game returns
    // in this case can be anything, so don't touch it.
    if (!existingNodes.contains(node))
        return NONE;

    auto batchNode = typeinfo_cast<CCSpriteBatchNode*>(node);
    if (!batchNode)
        return NONE;

    auto it = std::find(nodes.begin(), nodes.end(), batchNode);
    if (it != nodes.end())
        return it - nodes.begin();

    if (nodes.size() >= NONE)
        return NONE;

    nodes.push_back(batchNode);
    return nodes.size() - 1;
}
