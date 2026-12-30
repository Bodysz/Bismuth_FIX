#include "GroupManager.hpp"
#include "../profiler.hpp"

#include <Geode/binding/GJEffectManager.hpp>

using namespace geode::prelude;

PackedHSV packHSV(const ccHSVValue& hsv) {
    PackedHSV ret = {
        .hue        = hsv.h,
        .saturation = hsv.s,
        .brightness = hsv.v,
        .flags      = 0
    };

    if (hsv.absoluteSaturation) ret.flags |= HSV_SAT_ADD;
    if (hsv.absoluteBrightness) ret.flags |= HSV_VAL_ADD;

    return ret;
}

GroupCombination::GroupCombination(GameObject* object, bool isStatic, u32 areaClass)
    : isStatic(isStatic), areaClass(areaClass)
{
    if (!object->m_groups)
        return;

    usize count = 0;
    for (i32 i = 0; i < std::min<i32>(object->m_groupCount, ids.size()); i++) {
        // Levels can have any number in here, the game ignores the ones that don't exist
        auto id = (*object->m_groups)[i];
        if (id > 0 && id < GROUP_ID_COUNT)
            ids[count++] = id;
    }

    std::sort(ids.begin(), ids.begin() + count);
}

std::span<const GroupID> GroupCombination::getIds() const {
    usize count = 0;
    while (count < ids.size() && ids[count] != 0) count++;
    return { ids.data(), count };
}

std::size_t std::hash<GroupCombination>::operator()(const GroupCombination& comb) const noexcept {
    u64 hash = comb.isStatic ? 0x9e3779b97f4a7c15 : 0xcbf29ce484222325;
    for (auto id : comb.ids)
        hash = (hash ^ (u16)id) * 0x100000001b3;
    hash = (hash ^ comb.areaClass) * 0x100000001b3;
    return hash ^ (hash >> 32);
}

GroupCombinationIndex GroupManager::addObject(GameObject* object, bool isStatic, u32 areaClass) {
    auto comb = GroupCombination(object, isStatic, areaClass);

    if (!groupCombinations.empty() && groupCombinations[lastCombination] == comb)
        return lastCombination;

    auto [it, isNew] = groupCombinationIndicies.try_emplace(comb, groupCombinations.size());
    if (isNew)
        groupCombinations.push_back(comb);

    lastCombination = it->second;
    return lastCombination;
}

void GroupManager::finish() {
    groupCombinationStarts.assign(GROUP_ID_COUNT + 1, 0);

    for (const auto& comb : groupCombinations) {
        for (auto id : comb.getIds())
            groupCombinationStarts[id + 1]++;
    }

    for (usize id = 0; id < GROUP_ID_COUNT; id++) {
        if (groupCombinationStarts[id + 1] != 0)
            usedGroups.push_back(id);
        groupCombinationStarts[id + 1] += groupCombinationStarts[id];
    }

    groupCombinationList.resize(groupCombinationStarts.back());

    auto positions = groupCombinationStarts;
    for (GroupCombinationIndex i = 0; i < groupCombinations.size(); i++) {
        for (auto id : groupCombinations[i].getIds())
            groupCombinationList[positions[id]++] = i;
    }

    transformStates.resize(groupCombinations.size());
    groupStates.resize(groupCombinations.size());
    groupOpacities.assign(GROUP_ID_COUNT, 1.0f);
    triggerOpacities.assign(GROUP_ID_COUNT, 1.0f);
    changes.assign(groupCombinations.size(), 0);
    changedCombinations.clear();

    for (auto& state : groupStates) {
        state.opacity    = 1.0f;
        state.pulseIndex = 0;
        state.areaClass  = 0;
    }

    groupStateBuffer = Buffer::createDynamicDraw("GroupStateBuffer", groupStates.size() * sizeof(GroupCombinationState));
    pulseEntryBuffer = Buffer::createDynamicDraw("PulseEntryBuffer", 1024 * sizeof(PulseEntry));

    resetGroupStates();
}

void GroupManager::setAreaClass(GroupCombinationIndex index, u32 areaClass) {
    groupStates[index].areaClass = areaClass;
    markChanged(index, CHANGE_OTHER);
}

std::span<const GroupCombinationIndex> GroupManager::getCombinationsOfGroup(GroupID groupId) const {
    if (groupId <= 0 || groupId >= GROUP_ID_COUNT || groupCombinationStarts.empty())
        return {};

    u32 start = groupCombinationStarts[groupId];
    return { groupCombinationList.data() + start, groupCombinationStarts[groupId + 1] - start };
}

void GroupManager::bindBuffers() {
    groupStateBuffer->bindAsStorageBuffer(GROUP_STATE_BUFFER_BINDING);
    pulseEntryBuffer->bindAsStorageBuffer(PULSE_ENTRY_BUFFER_BINDING);
}

//// TRIGGER ACTIONS ////

void GroupManager::moveGroup(GroupID groupId, double deltaX, double deltaY) {
    auto delta = glm::dvec2(deltaX, deltaY);
    moveGroup(groupId, delta, delta);
}

void GroupManager::moveGroup(GroupID groupId, const glm::dvec2& staticDelta, const glm::dvec2& optimizedDelta) {
    for (auto index : getCombinationsOfGroup(groupId)) {
        transformStates[index].offset += groupCombinations[index].isStatic ? staticDelta : optimizedDelta;
        markChanged(index, CHANGE_TRANSFORM);
    }
}

// Rotations go clockwise in the game
static glm::dmat2 createRotation(double degrees) {
    double angle = glm::radians(-degrees);
    double c = std::cos(angle);
    double s = std::sin(angle);
    return { { c, s }, { -s, c } };
}

static glm::dmat2 getLinearPart(const CCAffineTransform& transform) {
    return { { transform.a, transform.b }, { transform.c, transform.d } };
}

static void transformPosition(
    GroupTransformState& state,
    const glm::dvec2& center,
    const glm::dmat2& linear,
    const glm::dvec2& translation
) {
    state.positionalTransform = linear * state.positionalTransform;
    state.offset = linear * (state.offset - center) + translation;
}

/*
    The game works out the angles of an object again after it got scaled around another one.
    Because of rounding an object that isn't rotated never gets back to exactly 0 degrees,
    and from then on its size at the edges of the screen is measured diagonally.
*/
static void markAsTurned(glm::dmat2& transform) {
    if (transform[1].x == 0.0)
        transform[1].x = 1e-12;
}

static float getStartAngle(u32 index) {
    return ((float)index - START_ANGLE_COUNT / 2) * START_ANGLE_STEP;
}

u32 getStartAngleIndex(float angle) {
    for (u32 i = 0; i < START_ANGLE_COUNT; i++) {
        if (getStartAngle(i) == angle)
            return i + 1;
    }
    return 0;
}

GroupTransformState::GroupTransformState() {
    for (u32 i = 0; i < angles.size(); i++)
        angles[i] = getStartAngle(i);
}

void GroupTransformState::addAngle(float angle) {
    for (auto& current : angles)
        current += angle;
    rotation += angle;
}

void GroupTransformState::forgetAngles() {
    angles.fill(std::numeric_limits<float>::quiet_NaN());
    rotation = 0.0f;
}

static u32 getDirectionOfAngle(float angle) {
    angle = std::abs(angle);

    if (std::isnan(angle))
        return DIRECTION_UNKNOWN;
    if (angle == 0.0f || angle == 180.0f)
        return DIRECTION_UPRIGHT;
    if (angle == 90.0f || angle == 270.0f)
        return DIRECTION_LYING;
    return DIRECTION_SLANTED;
}

u32 GroupTransformState::getDirections() const {
    u32 directions = 0;
    for (u32 i = 0; i < angles.size(); i++)
        directions |= getDirectionOfAngle(angles[i]) << ((i + 1) * DIRECTION_BITS);
    return directions;
}

void GroupManager::rotateGroup(GroupID groupId, double angle) {
    if (angle == 0.0)
        return;

    auto rotation = createRotation(angle);

    for (auto index : getCombinationsOfGroup(groupId)) {
        auto& state = transformStates[index];
        state.localTransform = rotation * state.localTransform;
        state.addAngle(angle);
        markChanged(index, CHANGE_TRANSFORM);
    }
}

void GroupManager::rotateGroupAround(
    GroupID groupId,
    const glm::dvec2& center,
    const glm::dvec2& extraMove,
    double angle,
    double objectAngle
) {
    auto rotation = createRotation(angle);

    for (auto index : getCombinationsOfGroup(groupId)) {
        transformPosition(transformStates[index], center, rotation, center + extraMove);
        markChanged(index, CHANGE_TRANSFORM);
    }

    rotateGroup(groupId, objectAngle);
}

void GroupManager::transformGroupAround(
    GroupID groupId,
    const glm::dvec2& center,
    const glm::dvec2& extraMove,
    const CCAffineTransform& transform
) {
    auto linear      = getLinearPart(transform);
    auto translation = glm::dvec2(transform.tx, transform.ty) + extraMove;

    for (auto index : getCombinationsOfGroup(groupId)) {
        auto& state = transformStates[index];
        transformPosition(state, center, linear, translation);
        state.localTransform = linear * state.localTransform;
        state.scaleTransform = linear * state.scaleTransform;
        markAsTurned(state.localTransform);
        markAsTurned(state.scaleTransform);
        state.forgetAngles();
        markChanged(index, CHANGE_TRANSFORM);
    }
}

void GroupManager::moveGroupAround(
    GroupID groupId,
    const glm::dvec2& center,
    const glm::dvec2& extraMove,
    const CCAffineTransform& transform,
    double objectAngle
) {
    auto linear      = getLinearPart(transform);
    auto translation = glm::dvec2(transform.tx, transform.ty) + extraMove;
    auto rotation    = createRotation(objectAngle);

    for (auto index : getCombinationsOfGroup(groupId)) {
        auto& state = transformStates[index];
        transformPosition(state, center, linear, translation);

        // The game doesn't check if the object is allowed to rotate here
        state.localTransform = rotation * state.localTransform;
        state.scaleTransform = rotation * state.scaleTransform;
        state.addAngle(objectAngle);
        markChanged(index, CHANGE_TRANSFORM);
    }
}

void GroupManager::scaleGroup(GroupID groupId, double scaleX, double scaleY) {
    for (auto index : getCombinationsOfGroup(groupId)) {
        transformStates[index].objectScale *= glm::dvec2(scaleX, scaleY);
        markChanged(index, CHANGE_TRANSFORM);
    }
}

//// RESET AND CHECKPOINTS ////

void GroupManager::resetGroupStates() {
    std::fill(transformStates.begin(), transformStates.end(), GroupTransformState {});
    for (u32 i = 0; i < groupStates.size(); i++)
        markChanged(i, CHANGE_TRANSFORM);
}

void GroupManager::storeCheckpoint(CheckpointObject* checkpoint) {
    storedCheckpoints[checkpoint] = transformStates;
}

void GroupManager::restoreCheckpoint(CheckpointObject* checkpoint, GJEffectManager* effectManager) {
    resetGroupStates();

    auto it = storedCheckpoints.find(checkpoint);
    if (it != storedCheckpoints.end() && it->second.size() == transformStates.size()) {
        transformStates = it->second;
        return;
    }

    // The checkpoint wasn't made while playing. The game only knows
    // how much every group moved in this case.
    std::unordered_map<int, std::pair<double, double>> offsets;
    effectManager->getLoadedMoveOffset(offsets);

    for (const auto& [groupId, offset] : offsets)
        moveGroup(groupId, offset.first, offset.second);
}

void GroupManager::removeCheckpoint(CheckpointObject* checkpoint) {
    storedCheckpoints.erase(checkpoint);
}

//// UPDATING ////

// There is no way back from transforms that are flatter than this
#define MIN_DETERMINANT 1e-9
#define MAX_ORIGIN 1e6

// The most a vector can grow by being multiplied with the matrix
static double getMaxScale(const glm::dmat2& matrix) {
    double xx = glm::dot(matrix[0], matrix[0]);
    double yy = glm::dot(matrix[1], matrix[1]);
    double xy = std::abs(glm::dot(matrix[0], matrix[1]));
    return std::sqrt(std::max(xx, yy) + xy);
}

/*
    Groups can be a hundred times bigger than they were and far away from the
    start of the level. A rounding error would grow together with them, unless
    the transform is applied around a point that ends up on the screen.
*/
static glm::dvec2 getOrigin(const GroupTransformState& state, const glm::dvec2& focus) {
    // Positions don't get rounded more than once if they are only moved
    if (state.positionalTransform == glm::dmat2(1.0))
        return glm::dvec2(0.0);

    double determinant = glm::determinant(state.positionalTransform);
    if (!(std::abs(determinant) > MIN_DETERMINANT))
        return glm::dvec2(0.0);

    // Whole numbers can be subtracted from a position without losing anything
    auto origin = glm::round(glm::inverse(state.positionalTransform) * (focus - state.offset));
    bool isUsable = std::abs(origin.x) < MAX_ORIGIN && std::abs(origin.y) < MAX_ORIGIN;
    return isUsable ? origin : glm::dvec2(0.0);
}

void GroupManager::updateBuffers(GJEffectManager* effectManager, const glm::dvec2& focus) {
    PROFILER_SCOPE("GroupManager::updateBuffers");

    updateOpacities(effectManager);
    updatePulseEntries(effectManager);
    uploadChanges(focus);
}

// Uploading a couple of states that didn't change is faster than starting another upload
#define MAX_UPLOAD_GAP 32

void GroupManager::uploadChanges(const glm::dvec2& focus) {
    if (changedCombinations.empty())
        return;

    for (auto index : changedCombinations) {
        if (!(changes[index] & CHANGE_TRANSFORM))
            continue;

        const auto& src = transformStates[index];
        auto& dst = groupStates[index];

        double transformScale = std::max(getMaxScale(src.localTransform), getMaxScale(src.scaleTransform));
        double objectScale    = std::max(std::abs(src.objectScale.x), std::abs(src.objectScale.y));

        dst.positionalTransform = glm::mat2(src.positionalTransform);
        dst.localTransform      = glm::mat2(src.localTransform);
        dst.scaleTransform      = glm::mat2(src.scaleTransform);
        auto origin = getOrigin(src, focus);
        auto offset = src.positionalTransform * origin + src.offset;

        dst.origin      = glm::vec2(origin);
        dst.offset      = glm::vec2(offset);
        dst.offsetRest  = glm::vec2(offset - glm::dvec2(glm::vec2(offset)));
        dst.objectScale = glm::vec2(src.objectScale);
        dst.cullScale   = transformScale * objectScale;
        dst.directions  = src.getDirections();
        dst.rotation    = src.rotation;
    }

    auto upload = [&](u32 start, u32 end) {
        groupStateBuffer->write(
            groupStates.data() + start,
            (end - start) * sizeof(GroupCombinationState),
            start * sizeof(GroupCombinationState)
        );
    };

    for (auto index : changedCombinations)
        changes[index] = 0;

    auto [first, last] = std::minmax_element(changedCombinations.begin(), changedCombinations.end());
    u32 start = *first;
    u32 end   = *last + 1;

    // There is no point in looking for gaps if nearly everything is moving
    if (end - start <= changedCombinations.size() * MAX_UPLOAD_GAP) {
        upload(start, end);
        changedCombinations.clear();
        return;
    }

    std::sort(changedCombinations.begin(), changedCombinations.end());
    end = start;

    for (auto index : changedCombinations) {
        if (index > end + MAX_UPLOAD_GAP) {
            upload(start, end);
            start = index;
        }
        end = index + 1;
    }

    upload(start, end);
    changedCombinations.clear();
}

// Objects in a disabled group are not drawn at all, unlike transparent ones
static constexpr float GROUP_DISABLED = -1.0f;

void GroupManager::updateOpacities(GJEffectManager* effectManager) {
    const auto& toggled = effectManager->m_toggledGroupsVector;

    for (auto groupId : transparentGroups)
        triggerOpacities[groupId] = 1.0f;
    transparentGroups.clear();

    for (const auto& [groupId, _] : effectManager->m_opacityEffectMap) {
        if (groupId <= 0 || groupId >= GROUP_ID_COUNT)
            continue;

        triggerOpacities[groupId] = effectManager->opacityModForGroup(groupId);
        transparentGroups.push_back(groupId);
    }

    for (auto groupId : usedGroups) {
        bool isDisabled = (usize)groupId < toggled.size() && !toggled[groupId];
        float opacity   = isDisabled ? GROUP_DISABLED : triggerOpacities[groupId];

        if (groupOpacities[groupId] == opacity)
            continue;

        groupOpacities[groupId] = opacity;

        for (auto index : getCombinationsOfGroup(groupId))
            markChanged(index, CHANGE_OPACITY);
    }

    for (auto index : changedCombinations) {
        if (!(changes[index] & CHANGE_OPACITY))
            continue;

        float opacity  = 1.0f;
        GroupID lastId = 0;

        for (auto id : groupCombinations[index].getIds()) {
            // Being in the same group twice only counts for movement
            if (id == lastId)
                continue;
            lastId = id;

            if (groupOpacities[id] == GROUP_DISABLED) {
                opacity = GROUP_DISABLED;
                break;
            }
            opacity *= groupOpacities[id];
        }
        groupStates[index].opacity = opacity;
    }
}

static PulseEntry createPulseEntry(const PulseEffectAction& action) {
    PulseEntry ret = {};

    ret.flags = PULSE_FLAG_IS_ACTIVE;
    ret.value = action.m_currentValue;

    if (action.m_mainOnly)     ret.flags |= PULSE_FLAG_IS_BASE_ONLY;
    if (action.m_detailOnly)   ret.flags |= PULSE_FLAG_IS_DETAIL_ONLY;
    if (action.m_isDynamicHsv) ret.flags |= PULSE_FLAG_IS_DYNAMIC_HSV;

    if (action.m_pulseEffectType == PulseEffectType::Hsv) {
        ret.flags |= PULSE_FLAG_IS_HSV;
        ret.hsv = packHSV(action.m_hsv);
        if (action.m_colorIndex > 0 && action.m_colorIndex < COLOR_CHANNEL_COUNT)
            ret.flags |= action.m_colorIndex;
    } else
        ret.color = action.m_color.r | (action.m_color.g << 8) | (action.m_color.b << 16);

    return ret;
}

void GroupManager::updatePulseEntries(GJEffectManager* effectManager) {
    for (auto index : pulsingCombinations) {
        groupStates[index].pulseIndex = 0;
        markChanged(index, CHANGE_OTHER);
    }
    pulsingCombinations.clear();

    const auto& pulsing = effectManager->m_unkVector2f0;
    const auto& actions = effectManager->m_pulseEffectMap;

    if (actions.empty())
        return;

    auto isPulsing = [&](GroupID id) {
        return (usize)id < pulsing.size() && pulsing[id];
    };

    for (auto groupId : usedGroups) {
        if (!isPulsing(groupId))
            continue;

        for (auto index : getCombinationsOfGroup(groupId)) {
            // Any value but zero, this gets replaced below
            if (groupStates[index].pulseIndex == 0)
                pulsingCombinations.push_back(index);
            groupStates[index].pulseIndex = 1;
        }
    }

    if (pulsingCombinations.empty())
        return;

    // This is so that pulse index 0 can be skipped immediately
    // without having to be checked
    pulseEntries.assign(1, PulseEntry {});

    for (auto index : pulsingCombinations) {
        u32 start      = pulseEntries.size();
        GroupID lastId = 0;

        for (auto id : groupCombinations[index].getIds()) {
            if (id == lastId || !isPulsing(id))
                continue;
            lastId = id;

            auto it = actions.find(id);
            if (it == actions.end())
                continue;

            for (const auto& action : it->second) {
                if (
                    action.m_currentValue > 0.0f &&
                    (action.m_pulseEffectType == PulseEffectType::Hsv ||
                     action.m_pulseEffectType == PulseEffectType::Color)
                ) {
                    pulseEntries.push_back(createPulseEntry(action));
                }
            }
        }

        markChanged(index, CHANGE_OTHER);

        if (pulseEntries.size() == start) {
            groupStates[index].pulseIndex = 0;
            continue;
        }

        pulseEntries.push_back(PulseEntry {});
        groupStates[index].pulseIndex = start;
    }

    pulseEntryBuffer->replace(pulseEntries);
}
