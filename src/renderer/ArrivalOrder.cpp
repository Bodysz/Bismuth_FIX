#include "ArrivalOrder.hpp"

#include <Geode/binding/CameraTriggerGameObject.hpp>
#include <Geode/binding/StartPosObject.hpp>

using namespace geode::prelude;

#define COLUMN_WIDTH 100.0f
#define MAX_COLUMN   100000.0f

// Distance between the player and the center of the screen
#define PLAYER_OFFSET 75.0f

// Linked objects come after the ones that are on the screen by themselves
#define SECTION_LINKED 0xffffffff

// The last number that was given out
static u32 getLastNumber() {
    auto parent = CCNode::create();
    auto child  = CCNode::create();
    parent->addChild(child);
    return child->getOrderOfArrival();
}

ArrivalOrder::ArrivalOrder(PlayLayer* layer) {
    float x = layer->m_startPosObject ? layer->m_startPosObject->getPositionX() : 0.0f;
    startPosition = x + CCDirector::get()->getWinSize().width * 0.5f + PLAYER_OFFSET;

    findToggles(layer);
}

void ArrivalOrder::findToggles(PlayLayer* layer) {
    std::vector<EffectGameObject*> triggers;

    for (auto object : CCArrayExt<GameObject*, false>(layer->m_objects)) {
        if (object->m_objectID != TOGGLE_TRIGGER_ID && object->m_objectID != STATIC_CAMERA_TRIGGER_ID)
            continue;

        // Nobody knows when these are going to be used
        auto trigger = static_cast<EffectGameObject*>(object);
        if (!trigger->m_isTouchTriggered && !trigger->m_isSpawnTriggered)
            triggers.push_back(trigger);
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

ArrivalOrder::Entrance ArrivalOrder::getEntrance(GameObject* object) const {
    float left = object->getObjectTextureRect().getMinX();

    // Really wide objects have to wait until the game looks at their section
    float sectionLeft = (object->m_outerSectionIndex - 2) * COLUMN_WIDTH;

    float position = waitForGroups(object, std::max({ left, sectionLeft, startPosition }));

    return {
        // Most objects are on a grid, this keeps them away from the edge of a step
        .position = (i32)std::floor(position + 0.25f),
        .section  = ((u32)object->m_outerSectionIndex << 16) | ((u32)object->m_middleSectionIndex & 0xffff),
        .index    = 0
    };
}

std::vector<u32> ArrivalOrder::findNumbers(const std::vector<GameObject*>& objects, const std::vector<bool>& separate) {
    std::vector<Entrance> entrances(objects.size());
    std::unordered_map<i32, i32> linkPositions;

    for (u32 i = 0; i < objects.size(); i++) {
        entrances[i] = getEntrance(objects[i]);
        entrances[i].index = i;

        if (i32 link = objects[i]->m_linkVisibleIndex; link > 0) {
            auto it = linkPositions.try_emplace(link, entrances[i].position).first;
            it->second = std::min(it->second, entrances[i].position);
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
    u32 count = 0;
    columnCounts.clear();

    for (const auto& entrance : entrances) {
        u32 column = getColumn(entrance.position);
        if (column >= columnCounts.size())
            columnCounts.resize(column + 1, count);

        if (objects[entrance.index]->m_glowSprite)
            count++;
        if (separate[entrance.index])
            numbers[entrance.index] = ++count;
    }

    columnCounts.push_back(count);

    start = getLastNumber();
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
