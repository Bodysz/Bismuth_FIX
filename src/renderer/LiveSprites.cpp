#include "LiveSprites.hpp"
#include "../profiler.hpp"

using namespace geode::prelude;

static_assert(sizeof(LiveVertex) == sizeof(ccV3F_C4B_T2F));
static_assert(sizeof(LiveVertex) * 4 == sizeof(ccV3F_C4B_T2F_Quad));

u32 LiveSprites::addPart(CCSprite* sprite, u8 node, u32 quadCapacity) {
    auto [it, isNew] = partInfos.try_emplace(getKey(sprite, node), PartInfo { (u32)partInfos.size(), quadCapacity });
    return it->second.index;
}

void LiveSprites::ignoreSprite(CCSprite* sprite) {
    ignoredSprites.insert(sprite);
}

void LiveSprites::clearParts() {
    partInfos.clear();
}

void LiveSprites::createBuffers() {
    partBuffer = Buffer::createDynamicDraw("LivePartBuffer", partInfos.size() * sizeof(LivePart));
    hasUploadedParts = false;

    if (!quadBuffer)
        quadBuffer = Buffer::createDynamicDraw("LiveVertexBuffer", 1024 * sizeof(ccV3F_C4B_T2F_Quad));
}

void LiveSprites::appendQuads(CCSprite* sprite, std::vector<ccV3F_C4B_T2F_Quad>& quads) {
    if (!sprite->isVisible())
        return;

    // The children have been sorted by the batch node
    auto children = sprite->getChildren();
    u32 count = children ? children->count() : 0;
    u32 index = 0;

    for (; index < count; index++) {
        auto child = static_cast<CCSprite*>(children->objectAtIndex(index));
        if (child->getZOrder() >= 0)
            break;
        appendQuads(child, quads);
    }

    if (!sprite->getDontDraw() && sprite->getDisplayedOpacity() != 0)
        quads.push_back(sprite->getQuad());

    for (; index < count; index++)
        appendQuads(static_cast<CCSprite*>(children->objectAtIndex(index)), quads);
}

void LiveSprites::update(const std::vector<CCSpriteBatchNode*>& nodes) {
    PROFILER_SCOPE("LiveSprites::update");

    if (!hasUploadedParts) {
        parts.assign(partInfos.size(), LivePart { 0, 0 });
        filledParts.clear();
    }

    for (auto index : filledParts)
        parts[index] = { 0, 0 };

    std::swap(filledParts, previousParts);
    filledParts.clear();
    remainingQuads.assign(nodes.size(), QuadRange {});
    quads.clear();
    owners.clear();

    for (usize i = 0; i < nodes.size(); i++) {
        auto children = nodes[i]->getChildren();
        if (!children || children->count() == 0)
            continue;

        nodes[i]->sortAllChildren();
        nodeQuads.clear();
        nodeOwners.clear();

        for (auto sprite : CCArrayExt<CCSprite*, false>(children)) {
            if (!ignoredSprites.empty() && ignoredSprites.contains(sprite))
                continue;

            // The game would normally do this while drawing the batch node
            sprite->updateTransform();

            auto it = partInfos.find(getKey(sprite, i));
            if (it == partInfos.end()) {
                appendQuads(sprite, nodeQuads);
                if (!ignoredSprites.empty())
                    nodeOwners.resize(nodeQuads.size(), sprite);
                continue;
            }

            u32 start = quads.size();
            appendQuads(sprite, quads);
            u32 count = quads.size() - start;

            if (count <= it->second.quadCapacity) {
                if (count > 0) {
                    parts[it->second.index] = { start, count };
                    filledParts.push_back(it->second.index);
                }
            } else {
                nodeQuads.insert(nodeQuads.end(), quads.begin() + start, quads.end());
                quads.resize(start);
            }

            if (!ignoredSprites.empty()) {
                nodeOwners.resize(nodeQuads.size(), sprite);
                owners.resize(quads.size(), sprite);
            }
        }

        remainingQuads[i] = { (u32)quads.size(), (u32)nodeQuads.size() };
        quads.insert(quads.end(), nodeQuads.begin(), nodeQuads.end());
        owners.insert(owners.end(), nodeOwners.begin(), nodeOwners.end());
    }

    uploadParts();
    quadBuffer->replace(quads);
}

void LiveSprites::uploadParts() {
    if (!hasUploadedParts) {
        partBuffer->replace(parts);
        hasUploadedParts = true;
        return;
    }

    // Objects that are close to each other usually have their parts close to each other as well
    u32 start = UINT32_MAX;
    u32 end   = 0;

    for (const auto& indices : { std::cref(filledParts), std::cref(previousParts) }) {
        for (auto index : indices.get()) {
            start = std::min(start, index);
            end   = std::max(end, index + 1);
        }
    }

    if (start < end)
        partBuffer->write(parts.data() + start, (end - start) * sizeof(LivePart), start * sizeof(LivePart));
}

void LiveSprites::bindForCulling() {
    partBuffer->bindAsStorageBuffer(LIVE_PART_BUFFER_BINDING);
}

void LiveSprites::bindForDrawing() {
    quadBuffer->bindAsStorageBuffer(LIVE_VERTEX_BUFFER_BINDING);
}
