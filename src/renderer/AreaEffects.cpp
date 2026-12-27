#include "AreaEffects.hpp"
#include "../profiler.hpp"

#include <Geode/binding/EnterEffectInstance.hpp>
#include <Geode/binding/EnterEffectObject.hpp>
#include <Geode/binding/GameToolbox.hpp>
#include <bit>

using namespace geode::prelude;

// Number of steps in the easing curves of the game
#define GAME_CURVE_STEPS 100
// And in the ones that the game calculates directly
#define DIRECT_CURVE_STEPS 1000

#define DIRECT_CURVE_FLAG  0x80000000u

// Easing buffer of triggers that don't use one of the game's curves
#define EASING_BUFFER_DIRECT -2

#define AREA_LISTS_START (ENTER_CHANNEL_LIMIT * 2)

// Effects can change a bit without having to make the lists again
#define REACH_FACTOR 1.25f
#define REACH_MARGIN 10.0f
#define REACH_UNKNOWN -1.0f

// The game sets this for channels that have custom enter effects
#define CUSTOM_ENTER_ID -15
#define MAX_CUSTOM_ENTER_CHANNEL 100

// Special groups that can be used as a center
#define CENTER_PLAYER_1 -1
#define CENTER_PLAYER_2 -2

// The game stops counting sections after this
#define MAX_SECTION_POSITION 1e7f

AreaEffects::AreaEffects(GJBaseGameLayer* layer, GroupManager& groupManager)
    : layer(layer), groupManager(groupManager) {}

//// OBJECTS ////

static u32 getVarianceIndex(GameObject* object) {
    return std::max<i32>(object->m_varianceIndex, 0) % AREA_VARIANCE_STARTS;
}

void AreaEffects::trackObject(GameObject* object) {
    trackedObjects.push_back({ object, getVarianceIndex(object) });
}

u32 AreaEffects::addObject(GameObject* object, const AreaTargets& targets) {
    u32 ret = getVarianceIndex(object);

    auto entry = targets.getEntry(object);
    if (!entry || !entry->parent)
        return ret;

    auto [it, isNew] = clusterIndices.try_emplace(entry->parent, (u32)clusters.size() + 1);
    if (isNew) {
        // Everything in the cluster depends on the parent, no matter who draws it
        trackObject(entry->parent);

        auto getCombination = [&](GameObject* member) {
            return groupManager.addObject(member, !member->m_isDecoration2, entry->areaClass);
        };

        clusters.push_back({
            .parentPosition    = ccPointToGLM(entry->parent->m_startPosition),
            .centerPosition    = ccPointToGLM(entry->center->m_startPosition),
            .parentCombination = getCombination(entry->parent),
            .centerCombination = getCombination(entry->center),
            .parentVariance    = getVarianceIndex(entry->parent),
            .parentInstance    = AREA_PARENT_NOT_SHOWN
        });
    }

    return ret | (it->second << AREA_VARIANCE_BITS);
}

void AreaEffects::setInstance(GameObject* object, u32 instance) {
    auto it = clusterIndices.find(object);
    if (it != clusterIndices.end())
        clusters[it->second - 1].parentInstance = instance;
}

void AreaEffects::finish(const AreaTargets& targets) {
    const auto& combinations = groupManager.getGroupCombinations();

    // Combinations that are affected by the same things can share a list
    std::map<std::pair<u32, std::vector<GroupID>>, u32> lists;

    for (GroupCombinationIndex i = 0; i < combinations.size(); i++) {
        const auto& combination = combinations[i];

        std::pair<u32, std::vector<GroupID>> key { combination.areaClass, {} };
        for (auto id : combination.getIds()) {
            if (targets.isTargeted(id))
                key.second.push_back(id);
        }

        if (key.first == 0 && key.second.empty())
            continue;

        auto [it, isNew] = lists.try_emplace(key, classCount + 1);
        if (isNew) {
            classCount++;
            for (const auto& target : targets.getTargets(key.first))
                targetLists[target].push_back(classCount);
            for (auto id : key.second)
                groupLists[id].push_back(classCount);
        }

        groupManager.setAreaClass(i, it->second);
    }

    for (auto [parent, index] : clusterIndices) {
        if (clusters[index - 1].parentInstance == AREA_PARENT_NOT_SHOWN)
            liveParents.push_back({ parent, index - 1 });
    }

    // These have to contain something
    if (clusters.empty())
        clusters.push_back({});

    clusterBuffer = Buffer::createStaticDraw("AreaClusterBuffer", clusters);
    effectBuffer  = Buffer::createDynamicDraw("AreaEffectBuffer", sizeof(AreaEffectBuffer));
    curveBuffer   = Buffer::createDynamicDraw("AreaCurveBuffer", sizeof(AreaCurveBuffer));
}

//// EFFECTS ////

static bool isAreaTrigger(GameObject* object) {
    return object->m_objectID >= FIRST_AREA_TRIGGER_ID && object->m_objectID <= LAST_AREA_TRIGGER_ID;
}

static u32 getEffectType(GJAreaActionType type) {
    switch (type) {
    case GJAreaActionType::Scale:  return AREA_TYPE_SCALE;
    case GJAreaActionType::Rotate: return AREA_TYPE_ROTATE;
    case GJAreaActionType::Move:   return AREA_TYPE_MOVE;
    case GJAreaActionType::Fade:   return AREA_TYPE_FADE;
    default:                       return AREA_TYPE_TINT;
    }
}

void AreaEffects::beginUpdate(GJAreaActionType type) {
    isUpdating  = true;
    currentType = type;
    activeEffects[getEffectType(type)].clear();
}

void AreaEffects::endUpdate() {
    isUpdating = false;
}

void AreaEffects::reset() {
    for (auto& effects : activeEffects)
        effects.clear();
    lastStep = UINT32_MAX;
}

void AreaEffects::beginFrame() {
    u32 step   = layer->m_gameState.m_commandIndex;
    isSameStep = step == lastStep;
    lastStep   = step;
    enterEdge  = layer->m_gameState.m_cameraLastPosition.x + layer->m_cameraWidth;

    for (auto [parent, index] : liveParents) {
        u32 state     = parent->m_isActivated ? AREA_PARENT_SHOWN : AREA_PARENT_NOT_SHOWN;
        auto& current = clusters[index].parentInstance;
        if (current == state)
            continue;

        current = state;
        clusterBuffer->write(&current, sizeof(current), index * sizeof(AreaCluster) + offsetof(AreaCluster, parentInstance));
    }
}

void AreaEffects::shuffleVariance() {
    varianceShift = random() % AREA_VARIANCE_STARTS;

    for (auto [object, variance] : trackedObjects)
        object->m_varianceIndex = (variance + varianceShift) % AREA_VARIANCE_STARTS;
}

glm::vec2 AreaEffects::getCenter(EnterEffectInstance* instance, GJAreaActionType type) const {
    const auto& state = layer->m_gameState;

    i32 id = instance->m_gameObject->m_specialTarget;
    if (id == 0)
        id = instance->m_centerID;

    if (id >= 0) {
        auto object = layer->tryGetMainObject(id);
        if (!object)
            return glm::vec2(0.0f);

        glm::vec2 position = ccPointToGLM(object->getRealPosition());

        // The game first undoes what the effects did to the object in the previous step
        bool isMoving = type != GJAreaActionType::Fade && type != GJAreaActionType::Tint;
        if (isMoving && object->m_unk4C8 < (i32)state.m_commandIndex)
            position -= glm::vec2(object->m_positionXOffset, object->m_positionYOffset);

        return position;
    }

    if (id == CENTER_PLAYER_1 || id == CENTER_PLAYER_2) {
        auto player = id == CENTER_PLAYER_2 && state.m_isDualMode ? layer->m_player2 : layer->m_player1;
        return ccPointToGLM(player->getPosition());
    }

    // The other ones are a certain point of the screen
    glm::vec2 point = { 0.5f, 0.5f };
    switch (id) {
    case -4:  point = { 0.0f, 0.0f }; break;
    case -5:  point = { 0.0f, 0.5f }; break;
    case -6:  point = { 0.0f, 1.0f }; break;
    case -7:  point = { 0.5f, 0.0f }; break;
    case -8:  point = { 0.5f, 1.0f }; break;
    case -9:  point = { 1.0f, 0.0f }; break;
    case -10: point = { 1.0f, 0.5f }; break;
    case -11: point = { 1.0f, 1.0f }; break;
    }

    auto winSize = CCDirector::get()->getWinSize();
    glm::vec2 cameraSize = { winSize.width / state.m_cameraZoom, winSize.height / state.m_cameraZoom };
    return ccPointToGLM(state.m_cameraPosition) + cameraSize * point;
}

void AreaEffects::setCurve(AreaEffect& effect, EnterEffectObject* object) {
    effect.curve      = 0;
    effect.curveSteps = 0.0f;

    i32 buffer = object->m_easingInBuffer;

    if (buffer == EASING_BUFFER_DIRECT) {
        std::pair<int, float> key { (int)object->m_easingInType, object->m_easingInRate };

        auto [it, isNew] = directCurves.try_emplace(key, (u32)directCurveValues.size());
        if (isNew) {
            for (u32 i = 0; i <= DIRECT_CURVE_STEPS; i++)
                directCurveValues.push_back(GameToolbox::getEasedValue((float)i / DIRECT_CURVE_STEPS, key.first, key.second));
        }

        effect.curve      = it->second | DIRECT_CURVE_FLAG;
        effect.curveSteps = DIRECT_CURVE_STEPS;
    } else if (buffer >= 0 && (usize)buffer + GAME_CURVE_STEPS < layer->m_enterEasingValues.size()) {
        effect.curve      = buffer;
        effect.curveSteps = GAME_CURVE_STEPS;
    }
}

AreaEffect AreaEffects::createEffect(EnterEffectInstance* instance, u32 type, const glm::vec2& center) {
    auto object = instance->m_gameObject;

    AreaEffect ret = {
        .center         = center,
        .offsetVariance = glm::vec2(instance->m_offsetVariance, instance->m_offsetYVariance),
        .length         = instance->m_length,
        .lengthVariance = instance->m_lengthVariance,
        .modFront       = instance->m_modFront,
        .modBack        = instance->m_modBack,
        .deadzone       = instance->m_deadzone,
        .flags          = type,
        .curve          = 0,
        .curveSteps     = 0.0f,
        .values         = glm::vec4(0.0f),
        .sections       = glm::vec4(0.0f)
    };

    switch (type) {
    case AREA_TYPE_SCALE:
        ret.values = glm::vec4(
            instance->m_scaleX, instance->m_scaleXVariance,
            instance->m_scaleY, instance->m_scaleYVariance
        );
        break;
    case AREA_TYPE_ROTATE:
        ret.values = glm::vec4(instance->m_rotation, instance->m_rotationVariance, 0.0f, 0.0f);
        break;
    case AREA_TYPE_MOVE:
        if (object->m_xyMode) {
            ret.flags |= AREA_FLAG_XY_MODE;
            ret.values = glm::vec4(
                instance->m_moveX, instance->m_moveXVariance,
                instance->m_moveY, instance->m_moveYVariance
            );
        } else {
            ret.values = glm::vec4(
                instance->m_moveDistance, instance->m_moveDistanceVariance,
                instance->m_moveAngle,    instance->m_moveAngleVariance
            );

            // The direction doesn't depend on the angle of the instance in this case
            if (object->m_startAngle && isAreaTrigger(object)) {
                const auto& direction = object->m_anglePosition;
                ret.values.z = glm::degrees(std::atan2(direction.y, direction.x)) + 90.0f;
                ret.values.w = 0.0f;
            }
        }
        break;
    case AREA_TYPE_FADE:
        ret.values = glm::vec4(instance->m_toOpacity, instance->m_fromOpacity, 0.0f, 0.0f);
        break;
    case AREA_TYPE_TINT:
        if (object->m_pulseMainOnly)   ret.flags |= AREA_FLAG_IS_BASE_ONLY;
        if (object->m_pulseDetailOnly) ret.flags |= AREA_FLAG_IS_DETAIL_ONLY;

        if (object->m_hsvEnabled) {
            const auto& hsv = instance->m_hsvValue;
            ret.flags |= AREA_FLAG_HSV;
            if (hsv.absoluteSaturation) ret.flags |= AREA_FLAG_HSV_SAT_ADD;
            if (hsv.absoluteBrightness) ret.flags |= AREA_FLAG_HSV_VAL_ADD;
            ret.values = glm::vec4(hsv.h, hsv.s, hsv.v, 0.0f);
        } else {
            i32 channel = object->m_tintChannelID;
            ret.curve  = channel > 0 && channel < COLOR_CHANNEL_COUNT ? channel : COLOR_CHANNEL_WHITE;
            ret.values = glm::vec4(instance->m_tint, 0.0f, 0.0f, 0.0f);
        }
        return ret;
    }

    setCurve(ret, object);
    return ret;
}

static float getSection(float position, float factor) {
    // Without a length or an offset there is nothing in reach at all
    if (std::isnan(position))
        return INT32_MIN;
    return (int)(std::clamp(position, 0.0f, MAX_SECTION_POSITION) * factor);
}

void AreaEffects::limitSections(AreaEffect& effect, EnterEffectInstance* instance, const glm::vec2& center) const {
    auto object = instance->m_gameObject;

    bool isHorizontal = object->m_directionType == 1;
    bool isVertical   = object->m_directionType == 2;

    // Effects with a direction go on forever on one side
    bool isHighOpen = object->m_inbound;
    bool isLowOpen  = isHorizontal || isVertical ? object->m_inbound == object->m_twoDirections : object->m_inbound;

    if (isLowOpen && isHighOpen)
        return;

    int range   = instance->m_lengthVariance + instance->m_length + instance->m_offset + instance->m_offsetVariance;
    float reach = 1.0f / std::min(std::abs(instance->m_modFront), std::abs(instance->m_modBack)) * (float)range;

    const glm::vec2 factor = { layer->m_sectionXFactor, layer->m_sectionYFactor };
    glm::vec4 sections;

    for (int i = 0; i < 2; i++) {
        bool isIgnored = i == 0 ? isVertical : isHorizontal;

        float low  = isIgnored || isLowOpen  ? 0.0f                 : center[i] - reach;
        float high = isIgnored || isHighOpen ? MAX_SECTION_POSITION : center[i] + reach;

        sections[i]     = getSection(low, factor[i]);
        sections[i + 2] = getSection(high, factor[i]);
    }

    effect.sections = sections;
    effect.flags   |= AREA_FLAG_HAS_SECTIONS;
}

void AreaEffects::onUpdate(EnterEffectInstance* instance) {
    if (!isUpdating || !instance->m_gameObject)
        return;

    auto object = instance->m_gameObject;
    u32 type    = getEffectType(currentType);

    bool isDirectional = object->m_directionType != 0;

    const glm::vec2 origin = getCenter(instance, currentType);
    glm::vec2 center = origin;
    center.x += instance->m_offset;
    center.y += isDirectional ? instance->m_offset : instance->m_offsetY;

    auto effect = createEffect(instance, type, center);

    if (object->m_directionType == 1)      effect.flags |= AREA_FLAG_HORIZONTAL;
    else if (object->m_directionType == 2) effect.flags |= AREA_FLAG_VERTICAL;
    else if (isDirectional)                effect.offsetVariance.y = instance->m_offsetVariance;

    if (object->m_inbound)
        effect.flags |= AREA_FLAG_INBOUND;

    // Makes both sides of the center behave the same
    if (object->m_twoDirections)
        effect.modFront = -std::abs(effect.modFront);

    if (type == AREA_TYPE_MOVE && object->m_relative && !object->m_xyMode) {
        effect.flags |= AREA_FLAG_RELATIVE;
        effect.values.z = object->m_relativeFade;
        effect.values.w = 0.0f;
    }

    if (type != AREA_TYPE_FADE && type != AREA_TYPE_TINT)
        limitSections(effect, instance, origin);

    activeEffects[type].push_back({
        .affected = {
            .type        = type,
            .targetIndex = std::max(instance->m_targetGroupIndex, 0),
            .groupId     = instance->m_targetGroupIndex > 0 ? 0 : instance->m_targetID
        },
        .effect = effect
    });
}

//// ENTER EFFECTS ////

static u32 getEnterEffectType(i32 objectId) {
    switch (objectId) {
    case FIRST_ENTER_EFFECT_TRIGGER_ID:     return AREA_TYPE_MOVE;
    case FIRST_ENTER_EFFECT_TRIGGER_ID + 1: return AREA_TYPE_ROTATE;
    case FIRST_ENTER_EFFECT_TRIGGER_ID + 2: return AREA_TYPE_SCALE;
    case FIRST_ENTER_EFFECT_TRIGGER_ID + 3: return AREA_TYPE_FADE;
    default:                                return AREA_TYPE_TINT;
    }
}

void AreaEffects::addEnterEffects() {
    auto& state = layer->m_gameState;

    enterEffects.clear();
    hasEnterEffects = false;

    auto addChannels = [&](auto& instances, const auto& channels, bool isEntering) {
        for (auto& [channel, effects] : instances) {
            if (
                channel < 0 || channel > MAX_CUSTOM_ENTER_CHANNEL || (usize)channel >= channels.size() ||
                channels[channel] != CUSTOM_ENTER_ID
            ) {
                continue;
            }

            // Everything goes the other way on the left side
            float direction = isEntering ? -1.0f : 1.0f;
            float edge      = isEntering ? enterEdge : state.m_cameraLastPosition.x;

            for (auto& instance : effects) {
                auto object = instance.m_gameObject;
                if (!object || object->m_objectID < FIRST_ENTER_EFFECT_TRIGGER_ID || object->m_objectID > LAST_ENTER_EFFECT_TRIGGER_ID)
                    continue;

                u32 type    = getEnterEffectType(object->m_objectID);
                auto effect = createEffect(&instance, type, glm::vec2(edge + instance.m_offset, 0.0f));

                effect.flags   |= AREA_FLAG_HORIZONTAL;
                effect.modFront = direction;
                effect.modBack  = direction;

                if (type == AREA_TYPE_MOVE && object->m_xyMode)
                    effect.values = glm::vec4(glm::vec4(effect.values) * direction);

                enterEffects.push_back({
                    .affected = {
                        .type      = type,
                        .enterList = (i32)AREA_LIST_OF_CHANNEL((u32)channel, isEntering)
                    },
                    .effect = effect
                });
            }
        }
    };

    addChannels(state.m_enterEffectInstanceVectors, state.m_enterChannelMap, true);
    addChannels(state.m_exitEffectInstanceVectors,  state.m_exitChannelMap,  false);

    std::stable_sort(enterEffects.begin(), enterEffects.end(), [](const auto& a, const auto& b) {
        return a.affected.type < b.affected.type;
    });

    hasEnterEffects = !enterEffects.empty();
}

//// CURVES ////

void AreaEffects::updateCurves() {
    const auto& variance   = layer->m_varianceValues;
    const auto& gameCurves = layer->m_enterEasingValues;

    // The game could also use a different part of a curve for something else
    bool isUpToDate = curves.size() == AREA_VARIANCE_COUNT + gameCurves.size() + directCurveValues.size() + 1 &&
                      std::memcmp(curves.data(), variance.data(), sizeof(variance)) == 0 &&
                      std::equal(gameCurves.begin(), gameCurves.end(), curves.begin() + AREA_VARIANCE_COUNT);
    if (isUpToDate)
        return;

    curves.assign(variance.begin(), variance.end());
    curves.insert(curves.end(), gameCurves.begin(), gameCurves.end());
    curves.insert(curves.end(), directCurveValues.begin(), directCurveValues.end());
    // There always has to be at least one value
    curves.push_back(0.0f);

    maxVariance = 0.0f;
    for (float value : variance)
        maxVariance = std::max(maxVariance, std::abs(value));

    curveReaches.clear();
    curveBuffer->replace(curves);
}

// The furthest something can be moved by an effect
float AreaEffects::getReach(const AreaEffect& effect) {
    if (AREA_FLAGS_TYPE(effect.flags) != AREA_TYPE_MOVE)
        return 0.0f;

    float strength = 1.0f;

    if (effect.curveSteps != 0.0f) {
        auto [it, isNew] = curveReaches.try_emplace(effect.curve, 1.0f);
        if (isNew) {
            // Some curves go past their end
            u32 start = AREA_VARIANCE_COUNT + effect.curve;
            for (u32 i = start; i <= start + (u32)effect.curveSteps && i < curves.size(); i++)
                it->second = std::max(it->second, std::abs(1.0f - curves[i]));
        }
        strength = it->second;
    }

    const auto& values = effect.values;
    float x = std::abs(values.x) + std::abs(values.y) * maxVariance;
    if ((effect.flags & AREA_FLAG_XY_MODE) == 0)
        return x * strength;

    float y = std::abs(values.z) + std::abs(values.w) * maxVariance;
    return std::sqrt(x * x + y * y) * strength;
}

//// DRAWING ////

void AreaEffects::updateLists() {
    u32 headCount = AREA_LISTS_START + classCount + 1;

    struct List {
        std::vector<u32> entries;
        u32 tintStart = 0;
        float reach = 0.0f;
    };

    std::vector<List> newLists(headCount);

    auto addToList = [&](u32 list, u32 entry, u32 type, float reach) {
        auto& dst = newLists[list];
        dst.entries.push_back(entry);
        if (type != AREA_TYPE_TINT)
            dst.tintStart = dst.entries.size();

        if (reach == REACH_UNKNOWN || dst.reach == REACH_UNKNOWN)
            dst.reach = REACH_UNKNOWN;
        else
            dst.reach += reach;
    };

    for (u32 i = 0; i < affected.size(); i++) {
        const auto& [type, targetIndex, groupId, enterList] = affected[i];
        float reach = listedReaches[i];

        if (enterList >= 0) {
            addToList(enterList, i, type, reach);
            continue;
        }

        if (targetIndex <= 0) {
            auto it = groupLists.find(groupId);
            if (it != groupLists.end()) {
                for (auto list : it->second)
                    addToList(AREA_LISTS_START + list, i, type, reach);
            }
            continue;
        }

        auto single = targetLists.find({ targetIndex, false });
        if (single != targetLists.end()) {
            for (auto list : single->second)
                addToList(AREA_LISTS_START + list, i, type, reach);
        }

        // The members of a cluster could be anywhere after being moved around their center
        if (type == AREA_TYPE_SCALE || type == AREA_TYPE_ROTATE)
            reach = REACH_UNKNOWN;

        auto linked = targetLists.find({ targetIndex, true });
        if (linked != targetLists.end()) {
            for (auto list : linked->second)
                addToList(AREA_LISTS_START + list, i | AREA_ENTRY_IS_LINKED, type, reach);
        }
    }

    lists.assign(headCount, 0);
    for (u32 i = 0; i < headCount; i++) {
        const auto& list = newLists[i];
        if (list.entries.empty())
            continue;

        lists[i] = lists.size();
        lists.push_back(list.entries.size());
        lists.push_back(list.tintStart);
        lists.push_back(std::bit_cast<u32>(list.reach));
        lists.insert(lists.end(), list.entries.begin(), list.entries.end());
    }
}

void AreaEffects::updateBuffers() {
    PROFILER_SCOPE("AreaEffects::updateBuffers");

    const auto& state = layer->m_gameState;

    // The game doesn't always go through these again after removing all the effects
    if (state.m_scaleEffectInstances.empty())  activeEffects[AREA_TYPE_SCALE].clear();
    if (state.m_rotateEffectInstances.empty()) activeEffects[AREA_TYPE_ROTATE].clear();
    if (state.m_moveEffectInstances.empty())   activeEffects[AREA_TYPE_MOVE].clear();
    if (state.m_tintEffectInstances.empty())   activeEffects[AREA_TYPE_TINT].clear();

    if (state.m_fadeEffectInstances.empty() || isSameStep)
        activeEffects[AREA_TYPE_FADE].clear();

    addEnterEffects();

    effects.clear();
    affected.clear();

    auto addEffect = [&](const ActiveEffect& active) {
        if (effects.size() >= AREA_EFFECT_LIMIT)
            return;
        effects.push_back(active.effect);
        affected.push_back(active.affected);
    };

    for (const auto& list : activeEffects) {
        for (const auto& active : list)
            addEffect(active);
    }
    for (const auto& active : enterEffects)
        addEffect(active);

    if (!effects.empty() || curves.empty()) {
        updateCurves();

        // These come after the curves of the game
        for (auto& effect : effects) {
            if (effect.curveSteps != 0.0f && (effect.curve & DIRECT_CURVE_FLAG) != 0)
                effect.curve = layer->m_enterEasingValues.size() + (effect.curve & ~DIRECT_CURVE_FLAG);
        }
    }

    bool areListsOutdated = lists.empty() || affected != listedAffected;

    for (u32 i = 0; i < effects.size() && !areListsOutdated; i++)
        areListsOutdated = getReach(effects[i]) > listedReaches[i];

    if (areListsOutdated) {
        listedAffected = affected;
        listedReaches.clear();
        for (const auto& effect : effects) {
            float reach = getReach(effect);
            listedReaches.push_back(reach != 0.0f ? reach * REACH_FACTOR + REACH_MARGIN : 0.0f);
        }

        updateLists();

        // This also takes care of the effects
        usize size = offsetof(AreaEffectBuffer, u_areaLists);
        std::vector<u8> content(size + lists.size() * sizeof(u32));
        std::memcpy(content.data(), effects.data(), effects.size() * sizeof(AreaEffect));
        std::memcpy(content.data() + size, lists.data(), lists.size() * sizeof(u32));
        effectBuffer->replace(content);
        uploadedEffects = effects;
    } else if (
        !effects.empty() &&
        std::memcmp(effects.data(), uploadedEffects.data(), effects.size() * sizeof(AreaEffect)) != 0
    ) {
        effectBuffer->write(effects.data(), effects.size() * sizeof(AreaEffect));
        uploadedEffects = effects;
    }
}

void AreaEffects::bindBuffers() {
    effectBuffer->bindAsStorageBuffer(AREA_EFFECT_BUFFER_BINDING);
    curveBuffer->bindAsStorageBuffer(AREA_CURVE_BUFFER_BINDING);
    clusterBuffer->bindAsStorageBuffer(AREA_CLUSTER_BUFFER_BINDING);
}
