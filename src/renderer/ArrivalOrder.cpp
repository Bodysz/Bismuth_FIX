#include "ArrivalOrder.hpp"

#include <Geode/binding/CameraTriggerGameObject.hpp>
#include <Geode/binding/StartPosObject.hpp>

using namespace geode::prelude;

#define COLUMN_WIDTH 100.0f
#define MAX_COLUMN   100000.0f

// Distance between the player and the center of the screen
#define PLAYER_OFFSET 75.0f

// The movement of the groups is only looked at this often
#define MOVE_STEP       10.0f
#define MOVE_STEP_LIMIT 20000
// The speed of the player doesn't change much more often than this
#define STEPS_PER_TIME  10

#define UPDATES_PER_SECOND 240.0f

// Linked objects come after the ones that are on the screen by themselves
#define SECTION_LINKED 0xffffffff

// The last number that was given out
static u32 getLastNumber() {
    auto parent = CCNode::create();
    auto child  = CCNode::create();
    parent->addChild(child);
    return child->getOrderOfArrival();
}

ArrivalOrder::ArrivalOrder(PlayLayer* layer) : layer(layer) {
    float x = layer->m_startPosObject ? layer->m_startPosObject->getPositionX() : 0.0f;
    playerDistance = CCDirector::get()->getWinSize().width * 0.5f + PLAYER_OFFSET;
    startPosition  = x + playerDistance;

    findTriggers(layer);
}

static bool movesToTheSide(EffectGameObject* trigger) {
    // Where these end up depends on the other groups
    if (trigger->m_useMoveTarget)
        return false;

    if (trigger->m_lockToPlayerX || trigger->m_lockToCameraX)
        return trigger->m_moveModX != 0.0f;

    return trigger->m_moveOffset.x != 0.0f;
}

void ArrivalOrder::findTriggers(PlayLayer* layer) {
    std::vector<EffectGameObject*> triggers;

    for (auto object : CCArrayExt<GameObject*, false>(layer->m_objects)) {
        i32 id = object->m_objectID;
        if (
            id != TOGGLE_TRIGGER_ID && id != STATIC_CAMERA_TRIGGER_ID &&
            id != MOVE_TRIGGER_ID && id != ROTATE_TRIGGER_ID
        )
            continue;

        // Nobody knows when these are going to be used
        auto trigger = static_cast<EffectGameObject*>(object);
        if (trigger->m_isTouchTriggered || trigger->m_isSpawnTriggered)
            continue;

        if (id == ROTATE_TRIGGER_ID)
            rotations.push_back(trigger);
        else if (id != MOVE_TRIGGER_ID)
            triggers.push_back(trigger);
        else if (!layer->m_isPlatformer && movesToTheSide(trigger))
            moves[trigger->m_targetGroupID].push_back(trigger);
    }

    std::stable_sort(triggers.begin(), triggers.end(), [](EffectGameObject* a, EffectGameObject* b) {
        return a->getPositionX() < b->getPositionX();
    });

    float halfWidth = CCDirector::get()->getWinSize().width * 0.5f;
    float screenRight = startPosition;
    GameObject* cameraTarget = nullptr;

    for (auto trigger : triggers) {
        if (trigger->m_objectID == TOGGLE_TRIGGER_ID) {
            float center = cameraTarget ? cameraTarget->getPositionX() : trigger->getPositionX() + PLAYER_OFFSET;
            screenRight = std::max(screenRight, center + halfWidth);
            toggles[trigger->m_targetGroupID].push_back({ screenRight, trigger->m_activateGroup });
        } else if (static_cast<CameraTriggerGameObject*>(trigger)->m_exitStatic) {
            cameraTarget = nullptr;
        } else if (trigger->m_moveTargetMode != MoveTargetType::YOnly) {
            cameraTarget = layer->tryGetMainObject(trigger->m_centerGroupID);
        }
    }
}

void ArrivalOrder::findTimes(float levelLength) {
    u32 count = std::clamp<u32>(levelLength / MOVE_STEP, 1, MOVE_STEP_LIMIT) + STEPS_PER_TIME;
    times.reserve(count + STEPS_PER_TIME);

    float last = 0.0f;
    while (times.size() < count) {
        float player = (times.size() + STEPS_PER_TIME) * MOVE_STEP - playerDistance;
        float next   = player > 0.0f ? layer->timeForPos({ player, 0.0f }, 0, 0, false, 0) : 0.0f;

        for (u32 i = 0; i < STEPS_PER_TIME; i++)
            times.push_back(last + (next - last) * i / STEPS_PER_TIME);
        last = next;
    }
}

float ArrivalOrder::getTime(float position) const {
    float step = std::clamp(position / MOVE_STEP, 0.0f, times.size() - 1.001f);
    u32 i = step;
    return times[i] + (times[i + 1] - times[i]) * (step - i);
}

float ArrivalOrder::getPosition(float time) const {
    auto next = std::upper_bound(times.begin(), times.end(), time);
    if (next == times.begin() || next == times.end())
        return (next - times.begin()) * MOVE_STEP;

    auto last = std::prev(next);
    return ((last - times.begin()) + (time - *last) / (*next - *last)) * MOVE_STEP;
}

const std::vector<float>& ArrivalOrder::getOffsets(i32 group) {
    auto [it, isNew] = offsets.try_emplace(group);
    auto& ret = it->second;
    if (!isNew)
        return ret;

    ret.resize(times.size());
    // What's left of every trigger once it's done
    std::vector<float> finished(times.size() + 1);

    for (auto trigger : moves[group]) {
        float from      = trigger->getPositionX() + playerDistance;
        float startTime = getTime(from);
        float endTime   = startTime + std::max(trigger->m_duration, 0.0f);
        bool isLocked   = trigger->m_lockToPlayerX || trigger->m_lockToCameraX;

        u32 i = std::clamp(std::ceil(from / MOVE_STEP), 0.0f, (float)times.size());
        for (; i < times.size() && times[i] < endTime; i++) {
            if (isLocked) {
                ret[i] += (i * MOVE_STEP - from) * trigger->m_moveModX;
                continue;
            }

            float progress = (times[i] - startTime) / (endTime - startTime);
            ret[i] += trigger->m_moveOffset.x *
                      GameToolbox::getEasedValue(progress, (int)trigger->m_easingType, trigger->m_easingRate);
        }

        finished[i] += isLocked ? (getPosition(endTime) - from) * trigger->m_moveModX : trigger->m_moveOffset.x;
    }

    float total = 0.0f;
    for (usize i = 0; i < ret.size(); i++) {
        total  += finished[i];
        ret[i] += total;
    }

    return ret;
}

void ArrivalOrder::countRotations() {
    if (layer->m_isPlatformer)
        return;

    for (auto trigger : rotations) {
        bool isTurning = trigger->m_rotationDegrees != 0.0f || trigger->m_times360 != 0;
        if (!isTurning && !trigger->m_lockObjectRotation)
            continue;
        if (!layer->tryGetMainObject(trigger->m_centerGroupID))
            continue;

        float startTime = getTime(trigger->getPositionX() + playerDistance);
        u32 updates     = std::max(trigger->m_duration, 0.0f) * UPDATES_PER_SECOND;

        u32 done = 0;
        usize i  = std::upper_bound(times.begin(), times.end(), startTime) - times.begin();
        for (; i < times.size() && done < updates; i++) {
            u32 next = std::min<u32>((times[i] - startTime) * UPDATES_PER_SECOND, updates);
            otherCounts[i] += next - done;
            done = next;
        }
    }
}

const ArrivalOrder::Lead* ArrivalOrder::getLead(GameObject* object) {
    if (moves.empty() || !object->m_groups)
        return nullptr;

    std::vector<i32> groups;
    for (i32 i = 0; i < object->m_groupCount; i++) {
        i32 group = (*object->m_groups)[i];
        if (moves.contains(group))
            groups.push_back(group);
    }

    if (groups.empty())
        return nullptr;

    if (groups == lastGroups)
        return lastLead;

    lastGroups = groups;
    std::sort(groups.begin(), groups.end());
    groups.erase(std::unique(groups.begin(), groups.end()), groups.end());

    auto it = leads.find(groups);
    if (it != leads.end())
        return lastLead = &it->second;

    Lead lead(times.size());
    for (i32 group : groups) {
        const auto& moved = getOffsets(group);
        for (usize i = 0; i < lead.size(); i++)
            lead[i] -= moved[i];
    }

    // It doesn't matter if the object leaves again after that
    float highest = -INFINITY;
    for (usize i = 0; i < lead.size(); i++) {
        highest = std::max(highest, lead[i] + i * MOVE_STEP);
        lead[i] = highest;
    }

    lastLead = &leads.emplace(std::move(groups), std::move(lead)).first->second;
    return lastLead;
}

float ArrivalOrder::findMeeting(const Lead& lead, float left) const {
    auto next = std::lower_bound(lead.begin(), lead.end(), left);
    // It never gets there
    if (next == lead.end())
        return left;
    if (next == lead.begin())
        return 0.0f;

    auto last = std::prev(next);
    return ((last - lead.begin()) + (left - *last) / (*next - *last)) * MOVE_STEP;
}

float ArrivalOrder::waitForGroups(GameObject* object, float position) const {
    if (toggles.empty() || !object->m_groups)
        return position;

    float shownAt = position;

    for (i32 i = 0; i < object->m_groupCount; i++) {
        auto it = toggles.find((*object->m_groups)[i]);
        if (it == toggles.end())
            continue;

        const auto& list = it->second;
        auto next = std::upper_bound(list.begin(), list.end(), shownAt, [](float x, const Toggle& toggle) {
            return x < toggle.position;
        });

        if (next == list.begin() || std::prev(next)->isOn)
            continue;

        next = std::find_if(next, list.end(), [](const Toggle& toggle) { return toggle.isOn; });
        if (next == list.end())
            return position;

        // The other groups could be off by then
        shownAt = next->position;
        i = -1;
    }

    return shownAt;
}

ArrivalOrder::Entrance ArrivalOrder::getEntrance(GameObject* object) {
    float left = object->getObjectTextureRect().getMinX();

    // Really wide objects have to wait until the game looks at their section
    float sectionLeft = (object->m_outerSectionIndex - 2) * COLUMN_WIDTH;

    left = std::max(left, sectionLeft);

    float position = std::max(left, startPosition);
    u32 column     = object->m_outerSectionIndex;

    if (auto lead = getLead(object)) {
        position = std::max(findMeeting(*lead, left), startPosition);
        // By then it's in another section too
        if (position > startPosition)
            column = getColumn(object->getPositionX() + position - left);
    }

    position = waitForGroups(object, position);

    return {
        // Most objects are on a grid, this keeps them away from the edge of a step
        .position = (i32)std::floor(position + 0.25f),
        .section  = (column << 16) | ((u32)object->m_middleSectionIndex & 0xffff),
        .index    = 0
    };
}

// These are put back into their object every time it enters
static bool hasAttachedColorSprite(GameObject* object) {
    return object->m_colorSprite && !object->m_unk28c;
}

std::vector<u32> ArrivalOrder::findNumbers(const std::vector<GameObject*>& objects, const std::vector<bool>& separate) {
    std::vector<Entrance> entrances;
    std::unordered_map<i32, i32> linkPositions;

    findTimes(layer->m_levelLength + playerDistance);

    // The exact numbers don't matter anymore once all of them come after the objects
    start = getLastNumber();
    bool isExact = !objects.empty() && start <= (u32)objects.back()->m_uniqueID;

    otherCounts.assign(times.size(), 0);
    if (isExact)
        countRotations();

    for (u32 i = 0; i < objects.size(); i++) {
        auto object = objects[i];
        i32 link    = object->m_linkVisibleIndex;

        if (!separate[i] && !object->m_glowSprite && link <= 0) {
            if (isExact && hasAttachedColorSprite(object)) {
                usize step = getEntrance(object).position / MOVE_STEP;
                otherCounts[std::min(step, otherCounts.size() - 1)]++;
            }
            continue;
        }

        auto& entrance = entrances.emplace_back(getEntrance(object));
        entrance.index = i;

        if (link > 0) {
            auto it = linkPositions.try_emplace(link, entrance.position).first;
            it->second = std::min(it->second, entrance.position);
        }
    }

    // Everything that is linked enters together with the first one
    if (!linkPositions.empty()) {
        for (auto& entrance : entrances) {
            auto it = linkPositions.find(objects[entrance.index]->m_linkVisibleIndex);
            if (it == linkPositions.end() || it->second == entrance.position)
                continue;

            entrance.position = it->second;
            entrance.section  = SECTION_LINKED;
        }
    }

    std::sort(entrances.begin(), entrances.end(), [](const Entrance& a, const Entrance& b) {
        return std::tie(a.position, a.section, a.index) < std::tie(b.position, b.section, b.index);
    });

    std::vector<u32> numbers(objects.size(), 0);
    u32 count  = 0;
    usize step = 0;
    columnCounts.clear();

    auto moveTo = [&](float position) {
        for (; step < otherCounts.size() && step * MOVE_STEP < position; step++) {
            columnCounts.resize(std::max<usize>(columnCounts.size(), getColumn(step * MOVE_STEP) + 1), count);
            count += otherCounts[step];
        }
        columnCounts.resize(std::max<usize>(columnCounts.size(), getColumn(position) + 1), count);
    };

    for (const auto& entrance : entrances) {
        moveTo(entrance.position);

        if (objects[entrance.index]->m_glowSprite)
            count++;
        if (separate[entrance.index])
            numbers[entrance.index] = ++count;
        else if (hasAttachedColorSprite(objects[entrance.index]))
            count++;
    }

    moveTo(times.size() * MOVE_STEP);
    columnCounts.push_back(count);

    offsets.clear();
    leads.clear();
    lastGroups.clear();
    return numbers;
}

void ArrivalOrder::finishAttempt(float screenRight) {
    if (columnCounts.empty())
        return;

    start += columnCounts[std::min<usize>(getColumn(screenRight), columnCounts.size() - 1)];
}

u32 ArrivalOrder::getColumn(float x) {
    return std::clamp(x / COLUMN_WIDTH, 0.0f, MAX_COLUMN);
}
