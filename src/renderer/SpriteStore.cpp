#include "SpriteStore.hpp"

#include <Geode/binding/EnhancedGameObject.hpp>

using namespace geode::prelude;

// Where the parts of an object go in the draw order
#define ORDER_BEHIND     0
#define ORDER_MAIN       2730
#define ORDER_IN_FRONT   5460
#define ORDER_PART_LIMIT 2700

// The game always uses this one for glow
#define GLOW_Z_ORDER -1000

// Sprites can be added to objects while playing
#define SPARE_LIVE_QUADS 8

// Objects that pulse to the song can get slightly bigger than this scale
#define MAX_AUDIO_SCALE 1.25f

// These are stored in 8 bits
#define MAX_MESH_TRIANGLES 255

// The culling shader counts these in 16 bits
#define MAX_CHUNK_TRIANGLES 65535

// Every chunk is a work group, drivers have to support at least this many
#define MAX_CHUNK_COUNT 65535

// Below this, finding the visible chunks takes longer than what it saves
#define MIN_CHUNKS_FOR_CULLING 2048

// Sorting takes a while in big levels, so it only happens again once this part of the objects could have changed places
#define ARRIVAL_STEPS 8

// Tag of the children that are a lighter version of the object
#define LIGHTER_CHILD_TAG 2
// Tag of the children that follow the color of the object no matter what
#define COLORED_CHILD_TAG 997

static u32 getColorChannel(int colorId) {
    return colorId > 0 && colorId < COLOR_CHANNEL_COUNT ? colorId : 0;
}

static std::vector<CCSprite*> getSortedChildren(CCSprite* sprite) {
    std::vector<CCSprite*> ret;

    auto children = sprite->getChildren();
    if (!children || children->count() == 0)
        return ret;

    ret.reserve(children->count());
    for (auto child : CCArrayExt<CCSprite*, false>(children))
        ret.push_back(child);

    auto isBehind = [](CCSprite* a, CCSprite* b) {
        if (a->getZOrder() != b->getZOrder())
            return a->getZOrder() < b->getZOrder();
        return a->getOrderOfArrival() < b->getOrderOfArrival();
    };

    if (!std::is_sorted(ret.begin(), ret.end(), isBehind))
        std::stable_sort(ret.begin(), ret.end(), isBehind);

    return ret;
}

static u32 countSprites(CCSprite* sprite) {
    if (!sprite)
        return 0;

    u32 count = 1;
    if (auto children = sprite->getChildren()) {
        for (auto child : CCArrayExt<CCSprite*, false>(children))
            count += countSprites(child);
    }
    return count;
}

SpriteStore::SpriteStore(
    PlayLayer* layer,
    BatchNodeTable& nodeTable,
    GroupManager& groupManager,
    LiveSprites& liveSprites
)
    : layer(layer), nodeTable(nodeTable), groupManager(groupManager), liveSprites(liveSprites), arrivalOrder(layer)
{
    enableSpriteMeshes = Mod::get()->getSettingValue<bool>("enable_sprite_meshes");

    // The first mesh is always the one that covers the whole sprite
    cutMeshes[{ 1.0f, 1.0f }] = addQuadMesh(1.0f, 1.0f);
}

//// ADDING OBJECTS ////

SpriteStore::SortedObject SpriteStore::createSortedObject(GameObject* object) {
    SortedObject ret;
    ret.startPosition = ccPointToGLM(object->m_startPosition);
    ret.uniqueID      = object->m_uniqueID;
    ret.zLayer        = (i32)object->m_zLayer != 0 ? (i32)object->m_zLayer : (i32)object->m_defaultZLayer;
    ret.zOrder        = object->m_zOrder != 0 ? object->m_zOrder : object->m_defaultZOrder;
    ret.parentMode    = object->getParentMode();
    ret.baseChannel   = getColorChannel(object->m_activeMainColorID);
    ret.detailChannel = getColorChannel(object->m_activeDetailColorID);
    ret.hasColorSprite       = object->m_colorSprite != nullptr;
    ret.isColorSpriteInFront = object->m_colorZLayerRelated;
    ret.neverBlends          = object->m_unk353;
    return ret;
}

// The game brings back this scale every time the level starts, some portals have a different one until then
static float getStartScale(float scale, float startScale) {
    return scale == startScale ? scale : (float)(i32)std::round(startScale * 1000.0f) / 1000.0f;
}

// Rotation and scale of the object, but without the ones done by triggers
static glm::mat2 getStartTransform(GameObject* object) {
    float angleX = glm::radians(-object->m_startRotationX);
    float angleY = glm::radians(-object->m_startRotationY);
    float scaleX = getStartScale(object->m_scaleX, object->m_startScaleX);
    float scaleY = getStartScale(object->m_scaleY, object->m_startScaleY);

    if (object->m_startFlipX) scaleX = -scaleX;
    if (object->m_startFlipY) scaleY = -scaleY;

    return {
        {  std::cos(angleY) * scaleX, std::sin(angleY) * scaleX },
        { -std::sin(angleX) * scaleY, std::cos(angleX) * scaleY }
    };
}

static u32 getRadiusCode(GameObject* object, float radius) {
    if (object->m_skipVisibilityCulling)
        return DRAW_ENTRY_NEVER_CULL;

    if (object->m_usesAudioScale && !object->m_hasNoAudioScale) {
        radius *= object->m_customAudioScale
            ? std::max(std::abs(object->m_minAudioScale), std::abs(object->m_maxAudioScale)) * MAX_AUDIO_SCALE
            : MAX_AUDIO_SCALE;
    }

    float code = std::ceil(radius / DRAW_ENTRY_RADIUS_STEP) + 1.0f;
    return code < DRAW_ENTRY_NEVER_CULL ? (u32)code : DRAW_ENTRY_NEVER_CULL;
}

void SpriteStore::reserve(u32 objectCount) {
    objects.reserve(objectCount);
    gameObjects.reserve(objectCount);
    instances.reserve(objectCount);
    objectStates.reserve(objectCount);
    sprites.reserve(objectCount * 2);
    spriteTriangleCounts.reserve(objectCount * 2);
}

void SpriteStore::addObject(
    GameObject* object,
    GroupCombinationIndex groupCombination,
    u32 area,
    GameObject* colorOwner,
    u32 portalColor
) {
    if (groupCombination > DRAW_ENTRY_GROUP_MASK) {
        valid = false;
        return;
    }

    auto sorted = createSortedObject(object);
    u32 info    = getObjectInfo(object, colorOwner ? colorOwner : object, portalColor);

    std::optional<SyncedAnimation> animation;
    if (object->getHasSyncedAnimation()) {
        animation = SyncedAnimation::find(static_cast<EnhancedGameObject*>(object));
        if (animation)
            SyncedAnimation::showImage(static_cast<EnhancedGameObject*>(object), animation->isMoving() ? 0 : animation->startImage);
    }

    currentTransform = getStartTransform(object);
    currentRadius    = 0.0f;

    u32 spriteStart = sprites.size();
    addRoots(object, sorted);

    if (animation && animation->isMoving())
        animateSprites(static_cast<EnhancedGameObject*>(object), *animation, spriteStart);

    sorted.groupAndRadius = groupCombination | (getRadiusCode(object, currentRadius) << DRAW_ENTRY_GROUP_BITS);

    instances.push_back({
        .startTransform = currentTransform,
        .info = info,
        .area = area
    });
    objectStates.push_back({ .fadeMargin = object->m_fadeMargin });

    if (hasSources)
        instanceIndices.emplace(object, instanceCount);
    instanceCount++;

    objects.push_back(sorted);
    gameObjects.push_back(object);
}

void SpriteStore::addLiveObject(GameObject* object) {
    auto sorted = createSortedObject(object);
    sorted.isLive          = true;
    sorted.object          = object;
    sorted.glowSprite      = object->m_glowSprite;
    sorted.colorSprite     = object->m_colorSprite;
    sorted.quadCount       = countSprites(object) + SPARE_LIVE_QUADS;
    sorted.detailQuadCount = sorted.hasColorSprite ? countSprites(object->m_colorSprite) + SPARE_LIVE_QUADS : 0;

    objects.push_back(sorted);
    gameObjects.push_back(object);
    liveObjectCount++;
}

// Rotating objects have the angle their children start from in the tag
static CCAffineTransform getStartOfRotation(CCSprite* sprite) {
    float rotationX = sprite->getRotationX();
    float rotationY = sprite->getRotationY();

    sprite->setRotation(sprite->getTag());
    auto ret = sprite->nodeToParentTransform();

    sprite->setRotationX(rotationX);
    sprite->setRotationY(rotationY);
    return ret;
}

void SpriteStore::addRoots(GameObject* object, SortedObject& sorted) {
    bool isRotating = object->getHasRotateAction() && !static_cast<EnhancedGameObject*>(object)->m_disableRotation;

    if (object->m_glowSprite && !object->m_hasNoGlow)
        sorted.glow = addRoot(object, object->m_glowSprite, Root::GLOW);

    sorted.main = addRoot(object, object, Root::MAIN);

    if (object->m_colorSprite) {
        // While it's a child of the object, it rotates as a whole. Only its children do otherwise.
        sorted.detail         = addRoot(object, object->m_colorSprite, Root::DETAIL, isRotating);
        sorted.separateDetail = isRotating
            ? addRoot(object, object->m_colorSprite, Root::DETAIL)
            : sorted.detail;
    }
}

SpriteStore::SpriteRange SpriteStore::addRoot(GameObject* object, CCSprite* sprite, Root root, bool isSpinning) {
    u32 start = sprites.size();

    // The space of an object starts in its center
    auto anchor    = sprite->getAnchorPointInPoints();
    auto transform = CCAffineTransformMake(1.0f, 0.0f, 0.0f, 1.0f, -anchor.x, -anchor.y);

    if (isSpinning) {
        auto rotation = CCAffineTransformRotate(CCAffineTransformMakeIdentity(), -CC_DEGREES_TO_RADIANS(sprite->getTag()));
        transform = CCAffineTransformConcat(transform, rotation);
    }

    // All objects are still hidden at this point, and hiding one also hides its color and glow sprite
    addTree(object, sprite, transform, { root, 0, isSpinning, { 0.0f, 0.0f } });

    u32 count = std::min<u32>(sprites.size() - start, ORDER_PART_LIMIT);
    return { start, count };
}

void SpriteStore::addTree(
    GameObject* object,
    CCSprite* sprite,
    const CCAffineTransform& transform,
    const TreeState& state
) {
    bool isRotating = object->getHasRotateAction() && !static_cast<EnhancedGameObject*>(object)->m_disableRotation;

    auto addChild = [&](CCSprite* child) {
        if (!child->isVisible() || child == object->m_colorSprite || child == object->m_glowSprite)
            return;

        auto childState = state;
        childState.depth++;

        bool startsSpinning = isRotating && state.depth == 0 && !state.isSpinning;
        if (startsSpinning) {
            childState.pivot      = CCPointApplyAffineTransform(child->getPosition(), transform);
            childState.isSpinning = true;
        }

        auto childTransform = startsSpinning ? getStartOfRotation(child) : child->nodeToParentTransform();
        addTree(object, child, CCAffineTransformConcat(childTransform, transform), childState);
    };

    auto children = getSortedChildren(sprite);
    usize index = 0;

    for (; index < children.size() && children[index]->getZOrder() < 0; index++)
        addChild(children[index]);

    if (!sprite->getDontDraw())
        addSprite(object, sprite, transform, state);

    for (; index < children.size(); index++)
        addChild(children[index]);
}

/*
    The game only updates the color and opacity of certain
    children. All the others keep the ones they started with.
*/
static u32 getMainColorSource(GameObject* object, CCSprite* sprite, u32 depth) {
    if (depth == 0)
        return object->m_isObjectBlack ? SPRITE_COLOR_STATIC : SPRITE_COLOR_BASE;

    if (depth > 1 || !object->m_hasCustomChild)
        return SPRITE_COLOR_STATIC;

    if (sprite->getTag() == LIGHTER_CHILD_TAG)
        return SPRITE_COLOR_LIGHTER;

    if (object->m_isColorSpriteBlack && sprite->getTag() != COLORED_CHILD_TAG)
        return SPRITE_COLOR_STATIC;

    return SPRITE_COLOR_BASE;
}

static u32 getMainOpacitySource(GameObject* object, CCSprite* sprite, u32 depth) {
    if (depth == 0)
        return SPRITE_OPACITY_BASE;

    if (depth > 1 || !object->m_hasCustomChild || object->m_blackChildOpacityLocked)
        return SPRITE_OPACITY_STATIC;

    if (sprite->getTag() == COLORED_CHILD_TAG || object->m_blackChildOpacity <= 0.0f)
        return SPRITE_OPACITY_BASE;

    return SPRITE_OPACITY_CHILD;
}

void SpriteStore::addSprite(
    GameObject* object,
    CCSprite* sprite,
    const CCAffineTransform& transform,
    const TreeState& state
) {
    if (!sprite->getTexture())
        return;

    u32 color   = SPRITE_COLOR_STATIC;
    u32 opacity = SPRITE_OPACITY_STATIC;

    if (state.root == Root::MAIN) {
        color   = getMainColorSource(object, sprite, state.depth);
        opacity = getMainOpacitySource(object, sprite, state.depth);
    } else if (state.depth <= 1) {
        color   = state.root == Root::GLOW ? SPRITE_COLOR_GLOW   : SPRITE_COLOR_DETAIL;
        opacity = state.root == Root::GLOW ? SPRITE_OPACITY_GLOW : SPRITE_OPACITY_DETAIL;
    }

    if (opacity == SPRITE_OPACITY_STATIC && sprite->getOpacity() == 0)
        return;

    const auto& shape = getShape(sprite);
    if (shape.mesh.count == 0)
        return;

    auto size = sprite->getTextureRect().size;

    glm::vec2 origin = ccPointToGLM(CCPointApplyAffineTransform(sprite->getOffsetPosition(), transform));
    glm::vec2 right  = glm::vec2(transform.a, transform.b) * size.width;
    glm::vec2 up     = glm::vec2(transform.c, transform.d) * size.height;

    glm::vec2 pivot = ccPointToGLM(state.pivot);

    float scale = std::max(glm::length(currentTransform[0]), glm::length(currentTransform[1])) * std::sqrt(2.0f);

    for (auto corner : { origin, origin + right, origin + up * shape.height, origin + right + up * shape.height }) {
        float distance = state.isSpinning
            ? (glm::length(pivot) + glm::distance(corner, pivot)) * scale
            : glm::length(currentTransform * corner);
        currentRadius = std::max(currentRadius, distance);
        currentLow    = glm::min(currentLow, corner);
        currentHigh   = glm::max(currentHigh, corner);
    }

    if (sprite->isFlipX()) {
        origin += right;
        right = -right;
    }

    if (sprite->isFlipY()) {
        origin += up;
        up = -up;
    }

    auto staticColor = sprite->getColor();

    sprites.push_back({
        .origin = origin,
        .right  = right,
        .up     = up,
        .pivot  = pivot,
        .frame    = shape.frame,
        .instance = (u32)instances.size(),
        .flags    = SPRITE_FLAGS_PACK(color, opacity, state.isSpinning ? 1 : 0, shape.mesh.count),
        .staticColor = { staticColor.r, staticColor.g, staticColor.b, sprite->getOpacity() }
    });
    spriteTriangleCounts.push_back(shape.mesh.count);

    if (hasSources) {
        sources.resize(sprites.size());
        sources.back() = { object, sprite };
        sourceIndices.try_emplace(sprite, sources.size() - 1);
    }
}

//// ANIMATIONS ////

SpriteStore::ImageSet SpriteStore::createImageSet(
    EnhancedGameObject* object,
    const SyncedAnimation& animation,
    u32 spriteStart
) {
    u32 partCount  = sprites.size() - spriteStart;
    u32 imageStart = sprites.size();

    ImageSet ret;
    ret.start = imageStart;

    currentLow = currentHigh = { 0.0f, 0.0f };

    for (u32 i = 0; i < animation.imageCount; i++) {
        SortedObject unused;
        SyncedAnimation::showImage(object, i);
        addRoots(object, unused);
    }

    ret.low  = currentLow;
    ret.high = currentHigh;

    // Without any triangle counts, the object just keeps its first image
    if (sprites.size() - imageStart != partCount * animation.imageCount) {
        log::warn("Images of object {} don't have the same number of sprites", object->m_objectID);
        sprites.resize(imageStart);
        spriteTriangleCounts.resize(imageStart);
        if (hasSources)
            sources.resize(imageStart);
        return ret;
    }

    if (hasSources)
        std::fill(sources.begin() + imageStart, sources.end(), Source {});

    // These are sorted by image at this point
    std::vector<Sprite> images(sprites.begin() + imageStart, sprites.end());
    ret.triangleCounts.assign(partCount, 0);

    for (u32 part = 0; part < partCount; part++) {
        for (u32 i = 0; i < animation.imageCount; i++) {
            const auto& image = images[i * partCount + part];
            u32 index = imageStart + part * animation.imageCount + i;

            sprites[index] = image;
            spriteTriangleCounts[index] = SPRITE_FLAGS_TRIANGLES(image.flags);
            ret.triangleCounts[part] = std::max(ret.triangleCounts[part], spriteTriangleCounts[index]);
        }
    }

    return ret;
}

void SpriteStore::animateSprites(EnhancedGameObject* object, const SyncedAnimation& animation, u32 spriteStart) {
    u32 spriteEnd = sprites.size();

    // Objects can have the same id but still look different, because of being flipped for example
    imageSetKey.assign({ (u32)object->m_objectID, animation.imageCount });
    for (u32 i = spriteStart; i < spriteEnd; i++) {
        const auto& sprite = sprites[i];
        for (float value : { sprite.origin.x, sprite.origin.y, sprite.right.x, sprite.right.y, sprite.up.x, sprite.up.y })
            imageSetKey.push_back(std::bit_cast<u32>(value));
        imageSetKey.push_back(sprite.frame);
    }

    auto it = imageSets.find(imageSetKey);
    if (it == imageSets.end())
        it = imageSets.emplace(imageSetKey, createImageSet(object, animation, spriteStart)).first;

    const auto& images = it->second;
    if (images.triangleCounts.size() != spriteEnd - spriteStart)
        return;

    u32 flags = SPRITE_FLAG_IS_ANIMATED | (animation.imageCount << SPRITE_IMAGE_COUNT_SHIFT);
    if (animation.isReversed)
        flags |= SPRITE_FLAG_IS_REVERSED;

    for (u32 i = spriteStart; i < spriteEnd; i++) {
        auto& sprite = sprites[i];
        u32 part = i - spriteStart;

        sprite.origin = glm::vec2(animation.imageTime, animation.startImage);
        sprite.right  = glm::vec2(0.0f);
        sprite.up     = glm::vec2(0.0f);
        sprite.frame  = images.start + part * animation.imageCount;
        sprite.flags |= flags;
        spriteTriangleCounts[i] = images.triangleCounts[part];

        if (hasSources)
            sources[i].isAnimated = true;
    }

    for (auto corner : { images.low, images.high, { images.low.x, images.high.y }, { images.high.x, images.low.y } })
        currentRadius = std::max(currentRadius, glm::length(currentTransform * corner));
}

//// MESHES AND FRAMES ////

SpriteStore::SpriteRange SpriteStore::addQuadMesh(float topLeft, float topRight) {
    u32 start = meshVertices.size();

    // The texture doesn't get bigger if the corner is above the sprite
    glm::vec4 tl = { 0.0f, topLeft,  0.0f, std::min(topLeft,  1.0f) };
    glm::vec4 tr = { 1.0f, topRight, 1.0f, std::min(topRight, 1.0f) };
    glm::vec4 bl = { 0.0f, 0.0f, 0.0f, 0.0f };
    glm::vec4 br = { 1.0f, 0.0f, 1.0f, 0.0f };

    // The game splits its quads this way
    for (const auto& vertex : { tl, bl, tr, br, tr, bl })
        meshVertices.push_back(vertex);

    return { start, 2 };
}

const SpriteStore::Shape& SpriteStore::getShape(CCSprite* sprite) {
    const auto& rect = sprite->getTextureRect();
    bool isCut = sprite->getUseVertexMod();

    ShapeKey key {
        .texture = sprite->getTexture(),
        .rect = { rect.origin.x, rect.origin.y, rect.size.width, rect.size.height },
        .cut = {},
        .isCut = isCut,
        .isRotated = sprite->isTextureRectRotated()
    };

    if (isCut) {
        key.cut = { sprite->getTlVertexMod(), sprite->getTrVertexMod() };
        if (sprite->isFlipX())
            std::swap(key.cut[0], key.cut[1]);
    }

    if (lastShape && key == lastShapeKey)
        return *lastShape;

    auto [it, isNew] = shapes.try_emplace(key);
    auto& shape = it->second;

    if (isNew) {
        shape.mesh  = getMesh(sprite);
        shape.frame = getFrame(sprite, shape.mesh.start);

        for (u32 i = 0; i < shape.mesh.count * 3; i++)
            shape.height = std::max(shape.height, meshVertices[shape.mesh.start + i].y);
    }

    lastShapeKey = key;
    lastShape    = &shape;
    return shape;
}

SpriteStore::SpriteRange SpriteStore::getMesh(CCSprite* sprite) {
    // Some slopes are regular sprites with their upper corners moved down
    if (sprite->getUseVertexMod()) {
        float topLeft  = 1.0f - sprite->getTlVertexMod();
        float topRight = 1.0f - sprite->getTrVertexMod();
        if (sprite->isFlipX())
            std::swap(topLeft, topRight);

        auto [it, isNew] = cutMeshes.try_emplace({ topLeft, topRight });
        if (isNew)
            it->second = addQuadMesh(topLeft, topRight);
        return it->second;
    }

    if (!enableSpriteMeshes)
        return { 0, 2 };

    const auto& corners = outlines.find(sprite);
    if (corners.size() < 3 || corners.size() > MAX_MESH_TRIANGLES + 2)
        return { 0, 2 };

    u32 start = meshVertices.size();
    for (usize i = 2; i < corners.size(); i++) {
        for (const auto& corner : { corners[0], corners[i - 1], corners[i] })
            meshVertices.push_back(glm::vec4(corner, corner));
    }
    return { start, (u32)corners.size() - 2 };
}

u32 SpriteStore::getFrame(CCSprite* sprite, u32 meshStart) {
    auto rect    = sprite->getTextureRect();
    auto texture = sprite->getTexture();

    glm::vec2 origin, right, up;

    if (!sprite->isTextureRectRotated()) {
        origin = { rect.origin.x, rect.origin.y + rect.size.height };
        right  = { rect.size.width, 0.0f };
        up     = { 0.0f, -rect.size.height };
    } else {
        origin = { rect.origin.x, rect.origin.y };
        right  = { 0.0f, rect.size.width };
        up     = { rect.size.height, 0.0f };
    }

    float contentScaleFactor = CCDirector::get()->getContentScaleFactor();
    glm::vec2 factor = {
        contentScaleFactor / texture->getPixelsWide(),
        contentScaleFactor / texture->getPixelsHigh()
    };

    origin *= factor;
    right  *= factor;
    up     *= factor;

    auto [it, isNew] = frameIndices.try_emplace(
        { origin.x, origin.y, right.x, right.y, up.x, up.y, (float)meshStart },
        (u32)frames.size()
    );

    if (isNew) {
        frames.push_back({
            .uvOrigin  = origin,
            .uvRight   = right,
            .uvUp      = up,
            .meshStart = meshStart,
            ._unused   = 0
        });
    }

    return it->second;
}

//// OBJECT INFO ////

u32 SpriteStore::getObjectInfo(GameObject* object, GameObject* colorOwner, u32 portalColor) {
    ObjectInfo info = {};

    if (object->getHasRotateAction()) {
        // This is in degrees and goes clockwise
        auto rotatingObject = static_cast<EnhancedGameObject*>(object);
        if (!rotatingObject->m_disableRotation)
            info.rotationSpeed = -glm::radians(rotatingObject->m_rotationDelta);
    }

    if (object->m_usesAudioScale && !object->m_hasNoAudioScale) {
        info.flags |= OBJECT_FLAG_USES_AUDIO_SCALE;

        if (object->m_customAudioScale) {
            info.flags |= OBJECT_FLAG_CUSTOM_AUDIO_SCALE;
            info.audioScaleMin = object->m_minAudioScale;
            info.audioScaleMax = object->m_maxAudioScale;
        }
    }

    if (colorOwner->m_baseUsesHSV && colorOwner->m_baseColor) {
        info.flags |= OBJECT_FLAG_HAS_BASE_HSV;
        info.baseHSV = packHSV(colorOwner->m_baseColor->m_hsv);
    }

    if (colorOwner->m_detailUsesHSV && colorOwner->m_detailColor) {
        info.flags |= OBJECT_FLAG_HAS_DETAIL_HSV;
        info.detailHSV = packHSV(colorOwner->m_detailColor->m_hsv);
    }

    if (object->m_customGlowColor)  info.flags |= OBJECT_FLAG_SPECIAL_GLOW_COLOR;
    if (object->m_glowColorIsLBG)   info.flags |= OBJECT_FLAG_IS_GLOW_COLOR_LBG;
    if (object->m_cantColorGlow)    info.flags |= OBJECT_FLAG_HAS_STATIC_GLOW_COLOR;
    if (!object->m_canRotateFree)   info.flags |= OBJECT_FLAG_CANT_ROTATE;
    else info.flags |= getStartAngleIndex(object->m_startRotationX) << OBJECT_FLAGS_START_ANGLE_SHIFT;
    if (object->m_isObjectBlack)    info.flags |= OBJECT_FLAG_IS_BLACK;
    if (object->m_customSpriteColor) info.flags |= OBJECT_FLAG_PULSES_AS_DETAIL;
    if (object->m_colorSprite)      info.flags |= OBJECT_FLAG_HAS_DETAIL;

    if (object->m_blackChildOpacityLocked) info.flags |= OBJECT_FLAG_ALWAYS_ANIMATES;

    if (object->m_unk353) info.flags |= OBJECT_FLAG_NEVER_BLENDS;

    if (object->m_startFlipX) info.flags |= OBJECT_FLAG_STARTS_FLIPPED_X;
    if (object->m_startFlipY) info.flags |= OBJECT_FLAG_STARTS_FLIPPED_Y;

    info.flags |= portalColor << OBJECT_FLAGS_PORTAL_COLOR_SHIFT;

    if (object->m_ignoreFade  || object->m_isDontFade)  info.flags |= OBJECT_FLAG_IGNORE_FADE;
    if (object->m_ignoreEnter || object->m_isDontEnter) info.flags |= OBJECT_FLAG_IGNORE_ENTER;

    if (object->m_intrinsicDontFade) {
        info.flags |= OBJECT_FLAG_NO_IDLE_FADE;

        if (object->m_isSolidColorBlock) {
            info.flags |= OBJECT_FLAG_BASE_BLENDING_FADES;
            if (object->m_colorSprite)
                info.flags |= OBJECT_FLAG_DETAIL_BLENDING_FADES;
        }
    }

    if (!object->m_useObjectRect) {
        auto size   = object->m_hasContentSize ? object->m_contentSize : object->getContentSize();
        info.width  = size.width;
        info.height = size.height;
    } else if (object->m_objectType == GameObjectType::Decoration) {
        info.flags |= OBJECT_FLAG_HAS_OWN_BOX;
        info.width  = object->m_width  * object->m_spriteWidthScale;
        info.height = object->m_height * object->m_spriteHeightScale;

        // The game only ever calculates this once, it stays the same when the object rotates
        auto offset = object->getBoxOffset();
        info.boxOffsetX = offset.x;
        info.boxOffsetY = offset.y;
    }

    info.objectOpacity = object->m_opacityMod2 > 0.0f ? object->m_opacityMod2 : 1.0f;
    info.childOpacity  = object->m_blackChildOpacity > 0.0f ? object->m_blackChildOpacity : 1.0f;
    info.glowOpacity   = object->m_opacityMod;
    info.enterChannel  = std::clamp<i32>(object->m_enterChannel, 0, ENTER_CHANNEL_LIMIT - 1);

    // Which batch node an object is in still depends on its own channels
    auto detailOwner   = object->m_colorSprite ? colorOwner : object;
    info.colorChannels = getColorChannel(colorOwner->m_activeMainColorID) |
                         (getColorChannel(detailOwner->m_activeDetailColorID) << 16);

    if (!objectInfos.empty() && objectInfos[lastObjectInfo] == info)
        return lastObjectInfo;

    auto [it, isNew] = objectInfoIndices.try_emplace(info, (u32)objectInfos.size());
    if (isNew)
        objectInfos.push_back(info);

    lastObjectInfo = it->second;
    return lastObjectInfo;
}

//// SORTING ////

/*
    Tells for a couple of blending states in which batch node a
    part of an object goes. Every bit of the mask is a combination
    of the base color (first bit) and detail color (second bit) blending.
*/
struct PlacementList {
    struct Placement {
        u8 node;
        u32 mask;
    };

    std::array<Placement, 4> placements;
    u32 count = 0;

    void add(u8 node, u32 state) {
        if (node == BatchNodeTable::NONE)
            return;

        for (u32 i = 0; i < count; i++) {
            if (placements[i].node == node) {
                placements[i].mask |= 1 << state;
                return;
            }
        }

        placements[count++] = { node, 1u << state };
    }

    // There is no need to look at the blending states if these are the only ones
    void simplify(u32 possibleStates) {
        for (u32 i = 0; i < count; i++) {
            if (placements[i].mask == possibleStates)
                placements[i].mask = DRAW_ENTRY_ALWAYS_SHOWN;
        }
    }

    auto begin() const { return placements.begin(); }
    auto end() const { return placements.begin() + count; }
};

void SpriteStore::findArrivals(const ChannelSet& blendingChannels, const ChannelSet& variableChannels) {
    std::vector<bool> separate(objects.size());

    for (usize i = 0; i < objects.size(); i++) {
        const auto& object = objects[i];
        u32 base = object.baseChannel, detail = object.detailChannel;

        // These always blend in the same way
        if (!object.hasColorSprite || object.neverBlends || detail == COLOR_CHANNEL_LIGHTER || detail == base)
            continue;

        if (blendingChannels[base] == blendingChannels[detail] && !variableChannels[base] && !variableChannels[detail])
            continue;

        separate[i] = true;
        // There is no order between sprites that are just added to what's behind them
        hasSeparateSprites |= !blendingChannels[detail] || variableChannels[detail];
    }

    if (hasSeparateSprites) {
        auto numbers = arrivalOrder.findNumbers(gameObjects, separate);
        for (usize i = 0; i < objects.size(); i++)
            objects[i].arrival = numbers[i];

        log::debug("Color sprites start after number {}, the last object has {}", arrivalOrder.getStart(), objects.back().uniqueID);
    }

    gameObjects.clear();
    gameObjects.shrink_to_fit();
}

bool SpriteStore::finishAttempt(float screenRight) {
    if (!hasSeparateSprites || objects.empty())
        return false;

    arrivalOrder.finishAttempt(screenRight);

    // All of them are already in front of the objects
    u32 lastObject = objects.back().uniqueID;
    if (sortedArrivalStart > lastObject)
        return false;

    u32 step = hasSources ? 1 : lastObject / ARRIVAL_STEPS;
    return arrivalOrder.getStart() - sortedArrivalStart >= step;
}

void SpriteStore::sortObject(
    const SortedObject& object,
    const ChannelSet& blendingChannels,
    const ChannelSet& variableChannels
) {
    PlacementList main, detail, separateDetail;
    u32 possibleStates = 0;

    for (u32 state = 0; state < 4; state++) {
        bool isBaseBlending   = state & 1;
        bool isDetailBlending = state & 2;

        if (object.neverBlends) {
            if (state != 0)
                continue;
        } else if (!variableChannels[object.baseChannel] && blendingChannels[object.baseChannel] != isBaseBlending)
            continue;

        if (object.neverBlends) {
            // The detail color doesn't matter either
        } else if (object.detailChannel == COLOR_CHANNEL_LIGHTER || object.detailChannel == object.baseChannel) {
            if (isBaseBlending != isDetailBlending)
                continue;
        } else if (!variableChannels[object.detailChannel] && blendingChannels[object.detailChannel] != isDetailBlending)
            continue;

        possibleStates |= 1 << state;

        bool isAttached = isBaseBlending == isDetailBlending;

        i32 mainLayer = object.zLayer;
        if (isBaseBlending && !isDetailBlending && object.hasColorSprite && !object.isColorSpriteInFront)
            mainLayer++;

        u8 mainNode = nodeTable.find(mainLayer, isBaseBlending, object.parentMode);
        main.add(mainNode, state);

        if (!object.hasColorSprite)
            continue;

        if (isAttached)
            detail.add(mainNode, state);
        else {
            i32 detailLayer = object.zLayer;
            if (isDetailBlending && object.isColorSpriteInFront)
                detailLayer++;
            separateDetail.add(nodeTable.find(detailLayer, isDetailBlending, object.parentMode), state);
        }
    }

    main.simplify(possibleStates);
    detail.simplify(possibleStates);
    separateDetail.simplify(possibleStates);

    u8 glowNode = nodeTable.find(object.zLayer, true, PARENT_MODE_GLOW);
    u32 detailOrder = object.isColorSpriteInFront ? ORDER_IN_FRONT : ORDER_BEHIND;

    // Among everything with the same z order, objects are drawn in the order they have been created in
    u32 arrival       = object.uniqueID;
    u32 detailArrival = object.arrival != 0 ? sortedArrivalStart + object.arrival : arrival;

    if (object.isLive) {
        if (object.glowSprite)
            addLiveEntry(object, object.glowSprite, glowNode, GLOW_Z_ORDER, arrival, ORDER_MAIN, object.detailQuadCount + SPARE_LIVE_QUADS);

        // This includes the color sprite if it's a child of the object
        for (const auto& placement : main)
            addLiveEntry(object, object.object, placement.node, object.zOrder, arrival, ORDER_MAIN, object.quadCount + object.detailQuadCount);

        for (const auto& placement : separateDetail)
            addLiveEntry(object, object.colorSprite, placement.node, object.zOrder, detailArrival, detailOrder, object.detailQuadCount);
        return;
    }

    addEntries(object, object.glow, glowNode, GLOW_Z_ORDER, arrival, ORDER_MAIN, DRAW_ENTRY_ALWAYS_SHOWN);

    for (const auto& placement : main)
        addEntries(object, object.main, placement.node, object.zOrder, arrival, ORDER_MAIN, placement.mask);

    for (const auto& placement : detail)
        addEntries(object, object.detail, placement.node, object.zOrder, arrival, detailOrder, placement.mask);

    for (const auto& placement : separateDetail)
        addEntries(object, object.separateDetail, placement.node, object.zOrder, detailArrival, detailOrder, placement.mask);
}

static u64 createSortKey(u8 node, i32 zOrder, u32 arrival, u32 order) {
    return ((u64)node << 56) |
           ((u64)std::clamp(zOrder + 0x8000, 0, 0xffff) << 40) |
           ((u64)std::min<u32>(arrival, 0x7ffffff) << 13) |
           order;
}

void SpriteStore::addEntries(
    const SortedObject& object,
    const SpriteRange& range,
    u8 node,
    i32 zOrder,
    u32 arrival,
    u32 order,
    u32 mask
) {
    if (node == BatchNodeTable::NONE)
        return;

    for (u32 i = 0; i < range.count; i++) {
        u32 sprite = range.start + i;

        pendingEntries.push_back({
            .key = createSortKey(node, zOrder, arrival, order + i),
            .entry = {
                .startPosition  = object.startPosition,
                .groupAndRadius = object.groupAndRadius,
                .spriteAndMask  = sprite | (mask << DRAW_ENTRY_SPRITE_BITS)
            },
            .triangleCount = spriteTriangleCounts[sprite]
        });
    }
}

void SpriteStore::addLiveEntry(
    const SortedObject& object,
    CCSprite* sprite,
    u8 node,
    i32 zOrder,
    u32 arrival,
    u32 order,
    u32 quadCount
) {
    if (node == BatchNodeTable::NONE)
        return;

    // This many sprites is not something the shader can handle
    if (quadCount * 2 > MAX_CHUNK_TRIANGLES)
        return;

    pendingEntries.push_back({
        .key = createSortKey(node, zOrder, arrival, order),
        .entry = {
            .startPosition  = object.startPosition,
            .groupAndRadius = 0,
            .spriteAndMask  = liveSprites.addPart(sprite, node, quadCount) | DRAW_ENTRY_IS_LIVE
        },
        .triangleCount = quadCount * 2
    });
}

void SpriteStore::addToChunkParts(const DrawEntry& entry) {
    if (entry.spriteAndMask & DRAW_ENTRY_IS_LIVE) {
        pendingParts.push_back({ .livePart = entry.spriteAndMask });
        return;
    }

    glm::vec2 position = entry.startPosition;
    u32 combination    = entry.groupAndRadius & DRAW_ENTRY_GROUP_MASK;

    u32 index = pendingPartIndices[combination];
    bool isKnown = index < pendingParts.size() &&
                   pendingParts[index].livePart == 0 &&
                   (pendingParts[index].groupAndRadius & DRAW_ENTRY_GROUP_MASK) == combination;

    if (!isKnown) {
        pendingPartIndices[combination] = pendingParts.size();
        pendingParts.push_back({ position, position, entry.groupAndRadius, 0 });
        return;
    }

    auto& part = pendingParts[index];
    part.low  = glm::min(part.low, position);
    part.high = glm::max(part.high, position);
    // The combination is the same, so this only compares the radius
    part.groupAndRadius = std::max(part.groupAndRadius, entry.groupAndRadius);
}

void SpriteStore::finishChunkParts() {
    if (chunks.empty())
        return;

    // Without any parts, the chunk always counts as visible
    if (pendingParts.size() > CHUNK_PART_LIMIT)
        pendingParts.clear();

    chunks.back().partStart = chunkParts.size();
    chunks.back().partCount = pendingParts.size();

    for (const auto& part : pendingParts) {
        if (part.livePart != 0) {
            // The index is in the same bits, which also makes sure that it's never zero
            static_assert(CHUNK_PART_IS_LIVE == DRAW_ENTRY_IS_LIVE);
            chunkParts.push_back({ .center = glm::vec2(0.0f), .extent = part.livePart, .groupAndRadius = 0 });
            continue;
        }

        glm::vec2 center = (part.low + part.high) * 0.5f;
        glm::vec2 extent = glm::ceil((part.high - part.low) * (0.5f / (float)CHUNK_PART_EXTENT_STEP));
        u32 groupAndRadius = part.groupAndRadius;

        if (!(extent.x <= CHUNK_PART_MAX_WIDTH && extent.y <= CHUNK_PART_MAX_HEIGHT)) {
            extent = { 0.0f, 0.0f };
            groupAndRadius |= DRAW_ENTRY_NEVER_CULL << DRAW_ENTRY_GROUP_BITS;
        }

        chunkParts.push_back({
            .center = center,
            .extent = (u32)extent.x | ((u32)extent.y << 16),
            .groupAndRadius = groupAndRadius
        });
    }

    pendingParts.clear();
}

std::vector<u32> SpriteStore::getSortedOrder() const {
    struct Item {
        u64 key;
        u32 index;
    };

    /*
        Sorts by one byte of the keys at a time, starting from the least important
        one. For this many entries that's a lot faster than comparing them.
    */
    std::vector<Item> items(pendingEntries.size()), sorted(pendingEntries.size());
    std::array<std::array<u32, 256>, sizeof(u64)> starts = {};

    for (u32 i = 0; i < items.size(); i++) {
        items[i] = { pendingEntries[i].key, i };
        for (u32 byte = 0; byte < sizeof(u64); byte++)
            starts[byte][(items[i].key >> (byte * 8)) & 0xff]++;
    }

    for (u32 byte = 0; byte < sizeof(u64); byte++) {
        u32 start = 0;
        bool isSame = false;

        for (auto& value : starts[byte]) {
            u32 count = value;
            isSame |= count == items.size();
            value = start;
            start += count;
        }

        if (isSame)
            continue;

        for (const auto& item : items)
            sorted[starts[byte][(item.key >> (byte * 8)) & 0xff]++] = item;
        std::swap(items, sorted);
    }

    std::vector<u32> order(items.size());
    for (u32 i = 0; i < items.size(); i++)
        order[i] = items[i].index;
    return order;
}

void SpriteStore::sortSprites(const ChannelSet& blendingChannels, const ChannelSet& variableChannels) {
    liveSprites.clearParts();
    sortedArrivalStart = arrivalOrder.getStart();
    pendingEntries.clear();
    pendingEntries.reserve(spriteTriangleCounts.size() + liveObjectCount);

    for (const auto& object : objects)
        sortObject(object, blendingChannels, variableChannels);

    entries.clear();
    entries.reserve(pendingEntries.size());
    chunks.clear();
    chunkParts.clear();
    chunkRanges.assign(nodeTable.getNodes().size(), ChunkRange {});
    triangleCount = 0;

    u32 currentNode = BatchNodeTable::NONE;
    u32 currentTriangles = 0;

    pendingPartIndices.assign(groupManager.getGroupCombinationCount(), 0);

    for (u32 index : getSortedOrder()) {
        const auto& pending = pendingEntries[index];
        u32 node = pending.key >> 56;

        if (
            node != currentNode ||
            chunks.back().entryCount == CHUNK_SIZE ||
            currentTriangles + pending.triangleCount > MAX_CHUNK_TRIANGLES
        ) {
            if (node != currentNode)
                chunkRanges[node].start = chunks.size();
            chunkRanges[node].count++;

            finishChunkParts();
            chunks.push_back({
                .entryStart    = (u32)entries.size(),
                .entryCount    = 0,
                .triangleStart = triangleCount,
                .partStart     = 0,
                .partCount     = 0,
                // Stays like this if all the chunks are looked at
                .visibleChunk  = (u32)chunks.size()
            });

            currentNode = node;
            currentTriangles = 0;
        }

        entries.push_back(pending.entry);
        addToChunkParts(pending.entry);
        chunks.back().entryCount++;
        currentTriangles += pending.triangleCount;
        triangleCount    += pending.triangleCount;
    }

    finishChunkParts();
    chunkCulling = chunks.size() >= MIN_CHUNKS_FOR_CULLING;
    pendingEntries = {};

    // The visible sprites are stored in 23 bits and the vertices in 31 bits
    if (
        entries.size() >= (1u << 23) ||
        triangleCount >= INT32_MAX / 3 ||
        chunks.size() > MAX_CHUNK_COUNT
    ) {
        valid = false;
    }
}

//// BUFFERS ////

void SpriteStore::createBuffers() {
    if (!spriteBuffer) {
        spriteBuffer     = Buffer::createStaticDraw("SpriteBuffer", sprites);
        instanceBuffer   = Buffer::createStaticDraw("ObjectInstanceBuffer", instances);
        objectInfoBuffer = Buffer::createStaticDraw("ObjectInfoBuffer", objectInfos);
        frameBuffer      = Buffer::createStaticDraw("SpriteFrameBuffer", frames);
        meshVertexBuffer = Buffer::createStaticDraw("MeshVertexBuffer", meshVertices);
        objectStateBuffer = Buffer::createStaticDraw("ObjectStateBuffer", objectStates);

        // None of this is needed anymore
        if (!hasSources)
            sprites  = {};
        instances    = {};
        objectStates = {};
        objectInfos  = {};
        frames       = {};
        meshVertices = {};
        objectInfoIndices.clear();
        frameIndices.clear();
        shapes.clear();
        lastShape = nullptr;
        cutMeshes.clear();
        imageSets.clear();
    }

    entryBuffer          = Buffer::createStaticDraw("DrawEntryBuffer", entries);
    chunkBuffer          = Buffer::createStaticDraw("ChunkBuffer", chunks);
    drawCommandBuffer    = Buffer::createGPUExclusive("DrawCommandBuffer", chunks.size() * sizeof(DrawCommand));
    visibleSpriteBuffer  = Buffer::createGPUExclusive("VisibleSpriteBuffer", entries.size() * sizeof(VisibleSprite));
    culledTriangleBuffer = Buffer::createGPUExclusive("CulledTriangleBuffer", triangleCount * sizeof(u32));

    chunkPartBuffer      = Buffer::createStaticDraw("ChunkPartBuffer", chunkParts);
    chunkDispatchBuffer  = Buffer::createDynamicDraw("ChunkDispatchBuffer", sizeof(DispatchCommand));

    entries    = {};
    chunkParts = {};

    liveSprites.createBuffers();
}

void SpriteStore::dispatchChunkCulling() {
    // The shader counts the visible chunks in here
    DispatchCommand dispatch { 0, 1, 1, (u32)chunks.size() };
    chunkDispatchBuffer->replace(&dispatch, sizeof(dispatch));

    chunkBuffer->bindAsStorageBuffer(CHUNK_BUFFER_BINDING);
    chunkPartBuffer->bindAsStorageBuffer(CHUNK_PART_BUFFER_BINDING);
    chunkDispatchBuffer->bindAsStorageBuffer(CHUNK_DISPATCH_BUFFER_BINDING);
    drawCommandBuffer->bindAsStorageBuffer(DRAW_COMMAND_BUFFER_BINDING);

    glDispatchCompute((chunks.size() + CHUNK_CULLING_GROUP_SIZE - 1) / CHUNK_CULLING_GROUP_SIZE, 1, 1);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT);
}

void SpriteStore::dispatchCulling() {
    objectInfoBuffer->bindAsStorageBuffer(OBJECT_INFO_BUFFER_BINDING);
    entryBuffer->bindAsStorageBuffer(DRAW_ENTRY_BUFFER_BINDING);
    spriteBuffer->bindAsStorageBuffer(SPRITE_BUFFER_BINDING);
    instanceBuffer->bindAsStorageBuffer(OBJECT_INSTANCE_BUFFER_BINDING);
    chunkBuffer->bindAsStorageBuffer(CHUNK_BUFFER_BINDING);
    drawCommandBuffer->bindAsStorageBuffer(DRAW_COMMAND_BUFFER_BINDING);
    visibleSpriteBuffer->bindAsStorageBuffer(VISIBLE_SPRITE_BUFFER_BINDING);
    culledTriangleBuffer->bindAsStorageBuffer(CULLED_TRIANGLE_BUFFER_BINDING);
    objectStateBuffer->bindAsStorageBuffer(OBJECT_STATE_BUFFER_BINDING);

    if (chunkCulling) {
        chunkDispatchBuffer->bindAs(GL_DISPATCH_INDIRECT_BUFFER);
        glDispatchComputeIndirect(0);
    } else
        glDispatchCompute(chunks.size(), 1, 1);

    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT);
}

void SpriteStore::bindForDrawing() {
    spriteBuffer->bindAsStorageBuffer(SPRITE_BUFFER_BINDING);
    visibleSpriteBuffer->bindAsStorageBuffer(VISIBLE_SPRITE_BUFFER_BINDING);
    culledTriangleBuffer->bindAsStorageBuffer(CULLED_TRIANGLE_BUFFER_BINDING);
    frameBuffer->bindAsStorageBuffer(SPRITE_FRAME_BUFFER_BINDING);
    meshVertexBuffer->bindAsStorageBuffer(MESH_VERTEX_BUFFER_BINDING);
}

void SpriteStore::bindDrawCommands() {
    drawCommandBuffer->bindAs(GL_DRAW_INDIRECT_BUFFER);
}

//// DEBUGGING ////

const SpriteStore::Source* SpriteStore::getSource(CCSprite* sprite) const {
    auto it = sourceIndices.find(sprite);
    return it != sourceIndices.end() ? &sources[it->second] : nullptr;
}

std::optional<u32> SpriteStore::getInstance(GameObject* object) const {
    auto it = instanceIndices.find(object);
    if (it == instanceIndices.end())
        return std::nullopt;
    return it->second;
}

std::vector<SpriteStore::DrawnSprite> SpriteStore::readDrawnSprites() {
    std::vector<DrawnSprite> ret;
    if (!hasSources || chunks.empty())
        return ret;

    std::vector<DrawCommand> commands(chunks.size());
    std::vector<u32> triangles(triangleCount);
    std::vector<VisibleSprite> visibleSprites(visibleSpriteBuffer->getSize() / sizeof(VisibleSprite));

    glMemoryBarrier(GL_ALL_BARRIER_BITS);
    drawCommandBuffer->read(commands.data(), commands.size() * sizeof(DrawCommand));
    culledTriangleBuffer->read(triangles.data(), triangles.size() * sizeof(u32));
    visibleSpriteBuffer->read(visibleSprites.data(), visibleSprites.size() * sizeof(VisibleSprite));

    for (usize node = 0; node < chunkRanges.size(); node++) {
        const auto& range = chunkRanges[node];
        for (u32 chunk = range.start; chunk < range.start + range.count; chunk++) {
            const auto& command = commands[chunk];
            u32 previous = UINT32_MAX;
            u32 previousLive = UINT32_MAX;

            for (u32 i = command.first / 3; i < (command.first + command.count) / 3; i++) {
                if ((triangles[i] & CULLED_TRIANGLE_IS_LIVE) != 0) {
                    u32 quad = (triangles[i] & ~CULLED_TRIANGLE_IS_LIVE) >> 1;
                    if (quad != previousLive)
                        ret.push_back({ .node = (u8)node, .liveQuad = quad });
                    previousLive = quad;
                    continue;
                }

                u32 index = triangles[i] >> 8;
                if (index == previous)
                    continue;

                previous = index;
                const auto& visible = visibleSprites[index];
                ret.push_back({ sources[visible.sprite], sprites[visible.sprite], visible, (u8)node, std::nullopt });
            }
        }

        // These come after everything else
        auto remaining = liveSprites.getRemainingQuads(node);
        for (u32 i = 0; i < remaining.count; i++)
            ret.push_back({ .node = (u8)node, .liveQuad = remaining.start + i });
    }

    return ret;
}
