#include "AreaTargets.hpp"

using namespace geode::prelude;

// The settings of the trigger are stored above the target group
#define TARGET_KEY_FACTOR 1000000

// What the game stores in the target group array for every target
#define TARGET_ARRAY_SINGLE   -1
#define TARGET_ARRAY_PARENTS  0
#define TARGET_ARRAY_CHILDREN 1
#define TARGET_ARRAY_CENTERS  2

template <typename T>
static T* getTargetArray(GJBaseGameLayer* layer, i32 index) {
    auto array = layer->m_targetGroupsArray;
    if (!array || index < 0 || (u32)index >= array->count())
        return nullptr;
    return static_cast<T*>(array->objectAtIndex(index));
}

static bool isInGroups(GameObject* object, const AreaTargets::GroupSet& groups) {
    for (auto id : GroupCombination(object, false).getIds()) {
        if (id > 0 && id < GROUP_ID_COUNT && groups[id])
            return true;
    }
    return false;
}

static std::vector<GroupID> getCommonGroups(GameObject* object, const AreaTargets::GroupSet& groups) {
    std::vector<GroupID> ret;
    for (auto id : GroupCombination(object, false).getIds()) {
        if (id > 0 && id < GROUP_ID_COUNT && groups[id])
            ret.push_back(id);
    }
    return ret;
}

void AreaTargets::find(GJBaseGameLayer* layer, const GroupSet& areaGroups, const GroupSet& unsupportedGroups) {
    classes.assign(1, {});

    GroupSet clusteredGroups;

    for (const auto& [key, value] : layer->m_targetGroups) {
        i32 groupId = key % TARGET_KEY_FACTOR;
        if (groupId <= 0 || groupId >= GROUP_ID_COUNT)
            continue;

        bool isSupported = areaGroups[groupId] && !unsupportedGroups[groupId];

        i32 index = value.first;
        if (index <= 0) {
            plainGroups.set(groupId);
            continue;
        }

        clusteredGroups.set(groupId);

        ObjectLists lists {
            .singles  = getTargetArray<CCArray>(layer, index + TARGET_ARRAY_SINGLE),
            .parents  = getTargetArray<CCArray>(layer, index + TARGET_ARRAY_PARENTS),
            .children = getTargetArray<CCDictionary>(layer, index + TARGET_ARRAY_CHILDREN),
            .centers  = getTargetArray<CCDictionary>(layer, index + TARGET_ARRAY_CENTERS)
        };
        objectLists.push_back(lists);

        if (lists.singles) {
            for (auto object : CCArrayExt<GameObject*, false>(lists.singles))
                addTarget(object, { index, false }, nullptr, nullptr, isSupported);
        }

        if (!lists.parents)
            continue;

        for (auto parent : CCArrayExt<GameObject*, false>(lists.parents)) {
            auto children = lists.getChildren(parent);
            auto center   = lists.getCenter(parent);
            if (!children)
                continue;

            for (auto object : CCArrayExt<GameObject*, false>(children))
                addTarget(object, { index, true }, parent, center, isSupported && center);
        }
    }

    // Without an index, the game uses the group itself
    plainGroups |= areaGroups & ~clusteredGroups;

    checkClusters(unsupportedGroups);
}

void AreaTargets::addTarget(
    GameObject* object,
    const Target& target,
    GameObject* parent,
    GameObject* center,
    bool isSupported
) {
    if (!object || object->m_uniqueID < 0)
        return;

    usize id = object->m_uniqueID;
    if (id >= entryIndices.size())
        entryIndices.resize(std::max(entryIndices.size() * 2, id + 1));

    if (entryIndices[id] == 0) {
        entries.push_back({ .object = object });
        entryIndices[id] = entries.size();
    }

    auto& entry = entries[entryIndices[id] - 1];

    auto [it, isNew] = classIndices.try_emplace({ entry.areaClass, target }, (ClassIndex)classes.size());
    if (isNew)
        classes.push_back({ entry.areaClass, target });
    entry.areaClass = it->second;

    if (!isSupported)
        entry.isSupported = false;

    if (!target.isLinked)
        return;

    // Following more than one parent at the same time
    if (entry.parent && (entry.parent != parent || entry.center != center))
        entry.isSupported = false;

    entry.parent = parent;
    entry.center = center;
}

/*
    To know where the parent of an object is, everything that happens
    to the object also has to happen to the parent. This is always the
    case unless a level does something unusual.
*/
void AreaTargets::checkClusters(const GroupSet& unsupportedGroups) {
    struct State {
        bool isChecked = false;
        bool isValid = false;
        std::vector<GroupID> groups;
    };

    // The parent and the center have to be checked only once
    std::unordered_map<GameObject*, State> states;

    auto isPartOf = [&](GameObject* object, const Entry& parent) {
        auto entry = object ? getEntry(object) : nullptr;
        return entry &&
               entry->isSupported &&
               entry->areaClass == parent.areaClass &&
               entry->parent == parent.object &&
               entry->center == parent.center &&
               !object->m_tempOffsetXRelated &&
               !isInGroups(object, unsupportedGroups) &&
               getCommonGroups(object, plainGroups) == getCommonGroups(parent.object, plainGroups);
    };

    for (auto& entry : entries) {
        if (!entry.parent || !entry.isSupported)
            continue;

        auto& state = states[entry.parent];
        auto parent = getEntry(entry.parent);

        if (!state.isChecked) {
            state.isChecked = true;
            state.isValid   = parent && isPartOf(entry.parent, *parent) && isPartOf(parent->center, *parent);
            state.groups    = getCommonGroups(entry.parent, plainGroups);
        }

        entry.isSupported = state.isValid &&
                            entry.areaClass == parent->areaClass &&
                            entry.center == parent->center &&
                            getCommonGroups(entry.object, plainGroups) == state.groups;
    }
}

const AreaTargets::Entry* AreaTargets::getEntry(GameObject* object) const {
    // Negative numbers end up being very large ones
    usize id = (u32)object->m_uniqueID;
    if (id >= entryIndices.size() || entryIndices[id] == 0)
        return nullptr;
    return &entries[entryIndices[id] - 1];
}

bool AreaTargets::isSupported(GameObject* object) const {
    auto entry = getEntry(object);
    return !entry || entry->isSupported;
}

std::vector<AreaTargets::Target> AreaTargets::getTargets(ClassIndex areaClass) const {
    std::vector<Target> ret;
    for (; areaClass != 0; areaClass = classes[areaClass].previous)
        ret.push_back(classes[areaClass].target);
    return ret;
}

bool AreaTargets::isAffected(GameObject* object) const {
    return getEntry(object) || isInGroups(object, plainGroups);
}

void AreaTargets::addLiveObject(const Entry& entry) {
    if (entry.parent)
        liveParents.insert(entry.parent);
}
