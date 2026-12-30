#include "ObjectClassifier.hpp"
#include "SyncedAnimation.hpp"

#include <Geode/binding/AdvancedFollowTriggerObject.hpp>
#include <Geode/binding/CheckpointGameObject.hpp>
#include <Geode/binding/EnhancedTriggerObject.hpp>
#include <Geode/binding/EnterEffectObject.hpp>
#include <Geode/binding/GameManager.hpp>
#include <Geode/binding/GradientTriggerObject.hpp>
#include <Geode/binding/KeyframeGameObject.hpp>
#include <Geode/binding/SFXTriggerGameObject.hpp>
#include <Geode/binding/TextGameObject.hpp>
#include <Geode/binding/TransformTriggerGameObject.hpp>

#include <ranges>

using namespace geode::prelude;

#define COLLISION_BLOCK_OBJECT_ID 143

#define STEPS_PER_SECOND 240.0f

// How far objects can drift before they are left to the game, and how many of them that can be
#define DRIFT_LIMIT        0.03f
#define DRIFT_OBJECT_LIMIT 4000

ObjectClassifier::ObjectClassifier(PlayLayer* layer, BatchNodeTable& nodeTable)
    : layer(layer), nodeTable(nodeTable)
{
    findSpecialGroups();
    findAreaTargets();
}

ObjectClassifier::Kind ObjectClassifier::getKind(GameObject* object) {
    void* table = *(void**)object;
    if (table == lastTable)
        return lastKind;

    lastTable = table;
    lastKind  = findKind(object, table);
    return lastKind;
}

ObjectClassifier::Kind ObjectClassifier::findKind(GameObject* object, void* table) {
    auto [it, isNew] = kinds.try_emplace(table, Kind::SPECIAL);
    if (!isNew)
        return it->second;

    if (typeinfo_cast<EffectGameObject*>(object))
        it->second = Kind::TRIGGER;
    else if (typeid(*object) == typeid(EnhancedGameObject))
        it->second = Kind::ENHANCED;
    else if (typeid(*object) == typeid(GameObject) || typeid(*object) == typeid(TextGameObject))
        it->second = Kind::SIMPLE;

    return it->second;
}

ObjectClassifier::TriggerKind ObjectClassifier::getTriggerKind(EffectGameObject* trigger) {
    void* table = *(void**)trigger;
    if (table == lastTriggerTable)
        return lastTriggerKind;

    auto [it, isNew] = triggerKinds.try_emplace(table, TriggerKind::OTHER);
    if (isNew)
        it->second = findTriggerKind(trigger);

    lastTriggerTable = table;
    lastTriggerKind  = it->second;
    return lastTriggerKind;
}

ObjectClassifier::TriggerKind ObjectClassifier::findTriggerKind(EffectGameObject* trigger) {
    if (typeinfo_cast<AdvancedFollowTriggerObject*>(trigger)) return TriggerKind::FOLLOW;
    if (typeinfo_cast<GradientTriggerObject*>(trigger))       return TriggerKind::GRADIENT;
    if (typeinfo_cast<SFXTriggerGameObject*>(trigger))        return TriggerKind::SFX;
    if (typeinfo_cast<CheckpointGameObject*>(trigger))        return TriggerKind::CHECKPOINT;
    if (typeinfo_cast<KeyframeGameObject*>(trigger))          return TriggerKind::KEYFRAME;
    if (typeinfo_cast<EnhancedTriggerObject*>(trigger))       return TriggerKind::ENHANCED;
    return TriggerKind::OTHER;
}

//// TRIGGERS ////

// These only do something with their target that doesn't involve the position of it
static bool isTargetPositionUnused(EffectGameObject* trigger) {
    switch (trigger->m_objectID) {
    case MOVE_TRIGGER_ID:
        return !trigger->m_useMoveTarget &&
               !trigger->m_isDirectionFollowSnap360 &&
               !trigger->m_isDynamicMode;
    case ROTATE_TRIGGER_ID:
        return !trigger->m_isDynamicMode &&
               !trigger->m_rotateFollowP1 &&
               !trigger->m_rotateFollowP2 &&
               trigger->m_rotationTargetID <= 0;
    case SCALE_TRIGGER_ID: {
        auto scale = static_cast<TransformTriggerGameObject*>(trigger);
        return !scale->m_relativeScale && !scale->m_relativeRotation;
    }
    case FOLLOW_TRIGGER_ID:
    case ALPHA_TRIGGER_ID:
    case PULSE_TRIGGER_ID:
    case TOGGLE_TRIGGER_ID:
    case SPAWN_TRIGGER_ID:
    case STOP_TRIGGER_ID:
    case TOUCH_TRIGGER_ID:
    case COUNT_TRIGGER_ID:
    case INSTANT_COUNT_TRIGGER_ID:
    case COLLISION_TRIGGER_ID:
    case ON_DEATH_TRIGGER_ID:
    case TOGGLE_ORB_ID:
        return true;
    default:
        return trigger->m_objectID >= FIRST_AREA_TRIGGER_ID &&
               trigger->m_objectID <= LAST_ENTER_EFFECT_TRIGGER_ID &&
               trigger->m_objectID != ADVANCED_FOLLOW_TRIGGER_ID;
    }
}

// Same as above, but these change every object in their target group on its own
static bool isTargetUnsupported(EffectGameObject* trigger) {
    int id = trigger->m_objectID;

    return id == FOLLOW_PLAYER_Y_TRIGGER_ID ||
           id == OBJECT_CONTROL_TRIGGER_ID ||
           id == ADVANCED_FOLLOW_TRIGGER_ID ||
           id == EDIT_ADVANCED_FOLLOW_TRIGGER_ID ||
           id == RETARGET_ADVANCED_FOLLOW_TRIGGER_ID;
}

// These make the game remember something about every object they affect
static bool isAreaTriggerSupported(EffectGameObject* trigger) {
    auto area = typeinfo_cast<EnterEffectObject*>(trigger);
    return area && !area->m_easeOutEnabled && !area->m_dontEditAreaParent;
}

// The distance between two neighbouring floats
static float getFloatPrecision(float value) {
    return std::nextafter(value, std::numeric_limits<float>::infinity()) - value;
}

// How much bigger a group gets, which makes everything that was lost before bigger too
static glm::vec2 getGrowth(EffectGameObject* trigger) {
    if (trigger->m_objectID != SCALE_TRIGGER_ID)
        return { 1.0f, 1.0f };

    auto getScale = [](float scale, bool isDivided) {
        return std::abs(isDivided && scale != 0.0f ? 1.0f / scale : scale);
    };

    auto scale = static_cast<TransformTriggerGameObject*>(trigger);
    return {
        getScale(scale->m_objectScaleX, scale->m_divideX),
        getScale(scale->m_objectScaleY, scale->m_divideY)
    };
}

/*
    The game rounds the position of every object to a float each step a group is being
    rotated or scaled. That's not much, but it adds up. Far into a level the objects end
    up visibly out of place, each one of them in a different direction.

    It's a lot worse when a group turns slowly. An object moves by nearly the same amount
    every step then, so it gets rounded the same way over and over again.
*/
static float getDrift(EffectGameObject* trigger, CCPoint center, float radius, glm::vec2 growth) {
    float steps = std::max(trigger->m_duration * STEPS_PER_SECOND, 1.0f);
    float precision = getFloatPrecision(std::max(std::abs(center.x), std::abs(center.y)));

    // The number of steps in a row that are rounded in the same direction
    float repeats = 1.0f;
    if (trigger->m_objectID == ROTATE_TRIGGER_ID) {
        float angle  = glm::radians(trigger->m_rotationDegrees + trigger->m_times360 * 360.0f) / steps;
        float change = radius * angle * angle;
        if (change > 0.0f)
            repeats = std::clamp(precision / change, 1.0f, steps);
    }

    return precision * std::sqrt(steps * repeats * std::max({ growth.x, growth.y, 1.0f }) / 12.0f);
}

// How far away the objects of a group usually are from a point
float ObjectClassifier::getGroupRadius(int id, CCPoint center) {
    if ((usize)id >= layer->m_groups.size() || !layer->m_groups[id])
        return 0.0f;

    auto [it, isNew] = groupShapes.try_emplace(id);
    auto& shape = it->second;

    if (isNew) {
        glm::dvec2 sum { 0.0 };
        double squares = 0.0;
        for (auto object : CCArrayExt<GameObject*, false>(layer->m_groups[id])) {
            auto position = glm::dvec2(ccPointToGLM(object->m_startPosition));
            sum     += position;
            squares += glm::dot(position, position);
        }

        double count = std::max(layer->m_groups[id]->count(), 1u);
        shape.middle = sum / count;
        shape.spread = squares / count - glm::dot(shape.middle, shape.middle);
    }

    auto offset = shape.middle - glm::dvec2(ccPointToGLM(center));
    return std::sqrt(std::max(shape.spread + glm::dot(offset, offset), 0.0));
}

void ObjectClassifier::addDriftingGroup(EffectGameObject* trigger) {
    int id = trigger->m_targetGroupID;
    if (id <= 0 || id >= GROUP_ID_COUNT || trigger->m_centerGroupID <= 0)
        return;

    auto center = layer->tryGetMainObject(trigger->m_centerGroupID);
    if (!center)
        return;

    float radius = getGroupRadius(id, center->m_startPosition);
    auto growth  = getGrowth(trigger);
    float drift  = getDrift(trigger, center->m_startPosition, radius, growth);

    // Nobody knows when these are going to be used
    if (!trigger->m_isTouchTriggered && !trigger->m_isSpawnTriggered)
        groupChanges[id].push_back({ trigger->m_startPosition.x, drift, growth });
    else if (drift > DRIFT_LIMIT)
        driftingGroups.push_back({ drift, id });
}

/*
    Some levels keep a group tiny until it's needed. The objects are only off by
    very little at first, but that gets a lot bigger together with the group.
*/
float ObjectClassifier::getHighestDrift(std::vector<GroupChange>& changes) {
    std::stable_sort(changes.begin(), changes.end(), [](const GroupChange& a, const GroupChange& b) {
        return a.position < b.position;
    });

    glm::vec2 laterGrowth = { 1.0f, 1.0f };
    float ret = 0.0f;

    for (const auto& change : std::views::reverse(changes)) {
        ret = std::max(ret, change.drift * std::max(laterGrowth.x, laterGrowth.y));
        laterGrowth = glm::max(laterGrowth * change.growth, 1.0f);
    }

    return ret;
}

void ObjectClassifier::findDriftingGroups() {
    for (auto& [id, changes] : groupChanges) {
        float drift = getHighestDrift(changes);
        if (drift > DRIFT_LIMIT)
            driftingGroups.push_back({ drift, id });
    }

    std::sort(driftingGroups.begin(), driftingGroups.end(), std::greater<>());
    usize objectCount = 0;

    for (auto [_, id] : driftingGroups) {
        if (unsupportedGroups.test(id) || (usize)id >= layer->m_groups.size() || !layer->m_groups[id])
            continue;

        usize count = layer->m_groups[id]->count();
        if (objectCount + count > DRIFT_OBJECT_LIMIT)
            continue;

        objectCount += count;
        unsupportedGroups.set(id);
    }
}

void ObjectClassifier::addPositionTargets(std::initializer_list<int> ids) {
    for (int id : ids) {
        bool isGroup = id >= 0 && id < GROUP_ID_COUNT;
        if (isGroup && knownPositionTargets[id])
            continue;

        if (isGroup)
            knownPositionTargets.set(id);
        positionTargets.insert(id);
    }
}

void ObjectClassifier::addTrigger(EffectGameObject* trigger) {
    int id = trigger->m_objectID;

    if (id == ROTATE_TRIGGER_ID || id == SCALE_TRIGGER_ID)
        addDriftingGroup(trigger);

    if (isTargetUnsupported(trigger))
        unsupportedTargets.insert(trigger->m_targetGroupID);

    // The triggers after these only edit the effects that already exist
    if (id >= FIRST_AREA_TRIGGER_ID && id < FIRST_EDIT_AREA_TRIGGER_ID) {
        auto& targets = isAreaTriggerSupported(trigger) ? areaTargetGroups : unsupportedTargets;
        targets.insert(trigger->m_targetGroupID);
    }

    if (!isTargetPositionUnused(trigger))
        addPositionTargets({ trigger->m_targetGroupID });

    addPositionTargets({
        trigger->m_centerGroupID,
        trigger->m_targetModCenterID,
        trigger->m_rotationTargetID,
        trigger->m_specialTarget
    });

    switch (getTriggerKind(trigger)) {
    case TriggerKind::FOLLOW: {
        auto follow = static_cast<AdvancedFollowTriggerObject*>(trigger);
        addPositionTargets({
            follow->m_startSpeedReference,
            follow->m_startDirectionReference,
            follow->m_maxRangeReference
        });
        break;
    }
    case TriggerKind::GRADIENT: {
        auto gradient = static_cast<GradientTriggerObject*>(trigger);
        addPositionTargets({
            gradient->m_upBottomLeftID,
            gradient->m_downBottomRightID,
            gradient->m_leftTopLeftID,
            gradient->m_rightTopRightID
        });
        break;
    }
    case TriggerKind::SFX: {
        auto sfx = static_cast<SFXTriggerGameObject*>(trigger);
        addPositionTargets({ sfx->m_sfxGroup, sfx->m_groupID });
        break;
    }
    case TriggerKind::CHECKPOINT:
        addPositionTargets({ static_cast<CheckpointGameObject*>(trigger)->m_respawnID });
        break;
    case TriggerKind::KEYFRAME:
        addPositionTargets({ static_cast<KeyframeGameObject*>(trigger)->m_keyframeGroup });
        break;
    case TriggerKind::ENHANCED: {
        auto enhanced = static_cast<EnhancedTriggerObject*>(trigger);
        addPositionTargets({
            enhanced->m_minXID,
            enhanced->m_minYID,
            enhanced->m_maxXID,
            enhanced->m_maxYID
        });
        break;
    }
    case TriggerKind::OTHER:
        break;
    }
}

void ObjectClassifier::findSpecialGroups() {
    for (auto object : CCArrayExt<GameObject*, false>(layer->m_objects)) {
        if (getKind(object) == Kind::TRIGGER)
            addTrigger(static_cast<EffectGameObject*>(object));
    }

    // Spawn triggers can make other triggers target a different group
    layer->addRemapTargets(areaTargetGroups);
    layer->addRemapTargets(unsupportedTargets);
    layer->addRemapTargets(positionTargets);

    for (int id : unsupportedTargets) {
        if (id > 0 && id < GROUP_ID_COUNT)
            unsupportedGroups.set(id);
    }

    findDriftingGroups();

    // The parent of a group always represents the position of that group
    for (auto [_, objects] : CCDictionaryExt<int, CCArray*>(layer->m_parentGroupsDict)) {
        for (auto object : CCArrayExt<GameObject*, false>(objects))
            usedPositions.insert(object);
    }

    for (int id : positionTargets) {
        if (id <= 0 || id >= GROUP_ID_COUNT || (usize)id >= layer->m_groups.size())
            continue;

        auto parents = static_cast<CCArray*>(layer->m_parentGroupsDict->objectForKey(id));
        if (parents && parents->count() > 0)
            continue;

        for (auto object : CCArrayExt<GameObject*, false>(layer->m_groups[id]))
            usedPositions.insert(object);
    }
}

void ObjectClassifier::findAreaTargets() {
    AreaTargets::GroupSet areaGroups;
    for (int id : areaTargetGroups) {
        if (id > 0 && id < GROUP_ID_COUNT)
            areaGroups.set(id);
    }

    areaTargets.find(layer, areaGroups, unsupportedGroups);

    for (const auto& entry : areaTargets.getEntries()) {
        if (entry.parent && isDrawable(entry.object) && !isSupported(entry.object))
            areaTargets.addLiveObject(entry);
    }
}

//// OBJECTS ////

bool ObjectClassifier::isInGroup(GameObject* object, const std::bitset<GROUP_ID_COUNT>& groups) const {
    if (!object->m_groups)
        return false;

    for (i32 i = 0; i < std::min<i32>(object->m_groupCount, 10); i++) {
        i32 id = (*object->m_groups)[i];
        if (id > 0 && id < GROUP_ID_COUNT && groups[id])
            return true;
    }
    return false;
}

bool ObjectClassifier::hasOnlySprites(CCSprite* sprite) {
    // Nearly all of the children have the same class
    static void* spriteTable = nullptr;

    auto children = sprite->getChildren();
    if (!children)
        return true;

    for (auto child : CCArrayExt<CCNode*, false>(children)) {
        void* table = *(void**)child;
        if (table != spriteTable) {
            if (!typeinfo_cast<CCSprite*>(child))
                return false;
            spriteTable = table;
        }

        if (!hasOnlySprites(static_cast<CCSprite*>(child)))
            return false;
    }
    return true;
}

static CCSpriteFrame* findFrame(const char* name) {
    auto cache = CCSpriteFrameCache::get();
    if (auto frame = typeinfo_cast<CCSpriteFrame*>(cache->m_pSpriteFrames->objectForKey(name)))
        return frame;

    // Frames can have a second name
    bool hasAlias = cache->m_pSpriteFramesAliases && cache->m_pSpriteFramesAliases->objectForKey(name);
    return hasAlias ? cache->spriteFrameByName(name) : nullptr;
}

static bool hasUsableImages(CCArray* names, EnhancedGameObject* object, bool needsSameSize) {
    if (names->count() < (u32)object->m_frames)
        return false;

    std::optional<CCSize> size;

    for (i32 i = 0; i < object->m_frames; i++) {
        // Some lists have more images than there are in the game. Looking for these the
        // usual way would return the placeholder of Geode.
        auto name  = names->stringAtIndex(i);
        auto frame = name ? findFrame(name->getCString()) : nullptr;
        if (!frame || frame->isUsingFallback())
            return false;

        if (!size)
            size = frame->getOriginalSize();
        if (needsSameSize && !size->equals(frame->getOriginalSize()))
            return false;
    }

    return true;
}

bool ObjectClassifier::isAnimationSupported(EnhancedGameObject* object) {
    if (!object->getHasSyncedAnimation() || !SyncedAnimation::find(object))
        return false;

    auto [it, isNew] = usableImages.try_emplace(object->m_objectID, false);
    if (isNew) {
        auto manager = GameManager::get();
        auto main    = typeinfo_cast<CCArray*>(manager->m_mainFramesForAnimation->objectForKey(object->m_objectID));
        auto detail  = typeinfo_cast<CCArray*>(manager->m_detailFramesForAnimation->objectForKey(object->m_objectID));

        // The color sprite only stays in the center if all the images have the same size
        bool hasColorSprite = object->m_colorSprite != nullptr;
        it->second = main && hasUsableImages(main, object, hasColorSprite) &&
                     (!hasColorSprite || !detail || hasUsableImages(detail, object, false));
    }
    return it->second;
}

bool ObjectClassifier::isPositionUsed(GameObject* object) const {
    return usedPositions.contains(object);
}

bool ObjectClassifier::isDrawable(GameObject* object) {
    return !object->isTrigger() &&
           !object->m_isHide &&
           !object->m_isInvisible &&
           !object->m_isUIObject &&
           object->m_objectID != GUIDE_OBJECT_ID &&
           object->m_objectID != KEYFRAME_OBJECT_ID;
}

bool ObjectClassifier::isSupported(GameObject* object) {
    auto kind = getKind(object);
    if (kind != Kind::SIMPLE && kind != Kind::ENHANCED)
        return false;

    // The game does something with these when they are touched or while they are visible
    if (
        object == layer->m_anticheatSpike ||
        object == layer->m_endPortal ||
        object->m_objectType == GameObjectType::Breakable ||
        object->m_objectType == GameObjectType::SecretCoin ||
        object->m_objectType == GameObjectType::UserCoin ||
        object->m_objectType == GameObjectType::Collectible ||
        object->m_objectID == COLLISION_BLOCK_OBJECT_ID ||
        object->m_isInvisibleBlock ||
        object->m_hasParticles ||
        object->m_hasAnimatedChild ||
        object->m_linkVisibleIndex > 0 ||
        object->m_addToNodeContainer ||
        object->m_isDisabled ||
        object->m_unk3F8
    ) {
        return false;
    }

    if (kind == Kind::ENHANCED) {
        auto enhanced = static_cast<EnhancedGameObject*>(object);
        bool isAnimated = enhanced->getHasSyncedAnimation() ||
                          enhanced->m_hasCustomAnimation ||
                          enhanced->m_usesSpecialAnimation ||
                          enhanced->m_animateOnTrigger;

        if (isAnimated && !isAnimationSupported(enhanced))
            return false;
    }

    // The color sprite can't be moved between batch nodes or has a transformation of its own
    if (object->m_colorSprite && (object->m_unk28c || object->m_colorSpriteLocked))
        return false;

    if (isInGroup(object, unsupportedGroups))
        return false;

    if (!areaTargets.isSupported(object) || areaTargets.isParentOfLiveObject(object))
        return false;

    // Speed portals always keep their x position, no matter how their groups are moved
    if (object->m_tempOffsetXRelated && (object->m_groupCount > 0 || areaTargets.isAffected(object)))
        return false;

    if (object->m_enterChannel < 0 || object->m_enterChannel >= ENTER_CHANNEL_LIMIT)
        return false;

    if (object->m_scaleX == 0.0f || object->m_scaleY == 0.0f)
        return false;

    i32 zLayer = (i32)object->m_zLayer != 0 ? (i32)object->m_zLayer : (i32)object->m_defaultZLayer;
    if (nodeTable.find(zLayer, false, object->getParentMode()) == BatchNodeTable::NONE)
        return false;

    return hasOnlySprites(object) &&
           (!object->m_colorSprite || hasOnlySprites(object->m_colorSprite)) &&
           (!object->m_glowSprite  || hasOnlySprites(object->m_glowSprite));
}
