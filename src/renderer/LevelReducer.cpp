#include "LevelReducer.hpp"

#include <unordered_set>

using namespace geode::prelude;

/*
    The game behaves differently if a group is empty or only has a
    single object. So there should always be at least this many left.
*/
#define MIN_OBJECTS_PER_GROUP 2

LevelReducer::LevelReducer(PlayLayer* layer, const ObjectClassifier& classifier)
    : layer(layer), classifier(classifier) {}

void LevelReducer::removeObject(GameObject* object) {
    // Anything else can still be touched by the player
    if (object->m_objectType != GameObjectType::Decoration)
        return;

    objects.push_back(object);

    if (!classifier.isPositionUsed(object))
        removedObjects.insert(object);
}

void LevelReducer::keepParents() {
    const auto& lists = classifier.getAreaTargets().getObjectLists();
    bool isFinished = false;

    // Keeping an object could mean that the parent of another cluster has to stay too
    while (!isFinished) {
        isFinished = true;

        auto keep = [&](GameObject* object) {
            if (!object || !removedObjects.contains(object))
                return;
            removedObjects.erase(object);
            isFinished = false;
        };

        for (const auto& list : lists) {
            if (!list.parents)
                continue;

            for (auto parent : CCArrayExt<GameObject*, false>(list.parents)) {
                if (hasRemainingChildren(list, parent)) {
                    keep(parent);
                    keep(list.getCenter(parent));
                }
            }
        }
    }
}

void LevelReducer::removeFromSections() {
    for (auto object : objects) {
        // Area triggers ignore objects that aren't in a section
        if (!removedObjects.contains(object) && classifier.getAreaTargets().isAffected(object))
            continue;

        layer->removeObjectFromSection(object);

        // The game will not put it back in a section like this
        object->m_outerSectionIndex = -1;

        removedCount++;
    }
}

bool LevelReducer::hasRemainingChildren(const AreaTargets::ObjectLists& list, GameObject* parent) const {
    auto children = list.getChildren(parent);
    if (!children)
        return false;

    auto objects = CCArrayExt<GameObject*, false>(children);
    return std::any_of(objects.begin(), objects.end(), [&](GameObject* object) {
        return !removedObjects.contains(object);
    });
}

template <typename F>
static void filterArray(CCArray* array, F&& shouldKeep) {
    if (!array)
        return;

    auto data = array->data;
    u32 count = 0;

    for (u32 i = 0; i < data->num; i++) {
        auto object = data->arr[i];
        if (shouldKeep(static_cast<GameObject*>(object)))
            data->arr[count++] = object;
        else
            object->release();
    }

    data->num = count;
}

static CCArray* getArray(const std::vector<CCArray*>& groups, usize groupId) {
    return groupId < groups.size() ? groups[groupId] : nullptr;
}

void LevelReducer::reduceGroup(usize groupId) {
    auto group = getArray(layer->m_groups, groupId);
    if (!group)
        return;

    // Too small to take anything out, so the game keeps on moving all of it
    if (group->count() <= MIN_OBJECTS_PER_GROUP) {
        for (auto object : CCArrayExt<GameObject*, false>(group))
            exceptions.insert(object);
        return;
    }

    usize remaining = 0;
    for (auto object : CCArrayExt<GameObject*, false>(group)) {
        if (!removedObjects.contains(object))
            remaining++;
    }

    if (remaining == group->count())
        return;

    std::vector<GameObject*> keptObjects;

    if (remaining < MIN_OBJECTS_PER_GROUP) {
        for (auto object : CCArrayExt<GameObject*, false>(group)) {
            if (remaining + keptObjects.size() >= MIN_OBJECTS_PER_GROUP)
                break;
            if (removedObjects.contains(object))
                keptObjects.push_back(object);
        }
    }

    auto isNeeded = [&](GameObject* object) {
        return !removedObjects.contains(object) ||
               std::find(keptObjects.begin(), keptObjects.end(), object) != keptObjects.end();
    };

    // The game checks if there are static objects to know what movement to use
    auto staticGroup = getArray(layer->m_staticGroups, groupId);
    if (staticGroup && staticGroup->count() > 0) {
        auto objects = CCArrayExt<GameObject*, false>(staticGroup);
        if (std::none_of(objects.begin(), objects.end(), isNeeded))
            keptObjects.push_back(static_cast<GameObject*>(staticGroup->objectAtIndex(0)));
    }

    // At least one of them has to show how far a silent move trigger has moved the group
    auto canMove = [](GameObject* object) { return !object->m_tempOffsetXRelated; };
    auto objects = CCArrayExt<GameObject*, false>(group);

    if (std::none_of(objects.begin(), objects.end(), [&](GameObject* object) { return canMove(object) && isNeeded(object); })) {
        auto movable = std::find_if(objects.begin(), objects.end(), canMove);
        if (movable != objects.end())
            keptObjects.push_back(*movable);
    }

    for (auto object : keptObjects)
        exceptions.insert(object);

    filterArray(group, isNeeded);
    filterArray(staticGroup, isNeeded);
    filterArray(getArray(layer->m_optimizedGroups, groupId), isNeeded);
}

void LevelReducer::reduceAreaTargets() {
    // Some of the lists are the groups themselves, these are already done
    std::unordered_set<CCArray*> groups(layer->m_groups.begin(), layer->m_groups.end());

    auto isNeeded = [&](GameObject* object) {
        return !removedObjects.contains(object);
    };

    for (const auto& list : classifier.getAreaTargets().getObjectLists()) {
        if (!groups.contains(list.singles))
            filterArray(list.singles, isNeeded);

        if (!list.parents)
            continue;

        for (auto parent : CCArrayExt<GameObject*, false>(list.parents)) {
            auto children = list.getChildren(parent);
            if (hasRemainingChildren(list, parent) && !groups.contains(children))
                filterArray(children, isNeeded);
        }

        filterArray(list.parents, [&](GameObject* parent) {
            return hasRemainingChildren(list, parent);
        });
    }
}

void LevelReducer::finish() {
    keepParents();
    removeFromSections();

    // Group 0 is not an actual group
    for (usize id = 1; id < layer->m_groups.size(); id++)
        reduceGroup(id);

    reduceAreaTargets();

    // The game goes through these for every checkpoint
    std::erase_if(layer->m_dynamicSaveObjects, [&](GameObject* object) {
        return isUntouched(object);
    });
}
