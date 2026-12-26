#pragma once

#include <Geode/Geode.hpp>
#include <common.hpp>
#include <bitset>
#include <map>
#include "GroupManager.hpp"
#include "ObjectSet.hpp"

/*
    Area triggers can treat objects that are linked together or have a
    parent as one. When the level loads, the game splits the targets of
    every area trigger into objects that are on their own and clusters
    of objects that follow their parent.

    This looks at the result of that and finds out for every object
    in what way it gets affected by which targets.
*/
class AreaTargets {
public:
    using GroupSet = std::bitset<GROUP_ID_COUNT>;

    // The same set of targets always has the same class, 0 means no targets at all
    using ClassIndex = u32;

    struct Target {
        // Index the game uses to find the objects of a target group
        i32 index = 0;
        bool isLinked = false;

        auto operator<=>(const Target&) const = default;
    };

    struct Entry {
        GameObject* object = nullptr;
        ClassIndex areaClass = 0;
        bool isSupported = true;

        // Only if the object is part of a cluster
        GameObject* parent = nullptr;
        GameObject* center = nullptr;
    };

    // The objects of a target group the way the game has split them
    struct ObjectLists {
        cocos2d::CCArray* singles = nullptr;
        cocos2d::CCArray* parents = nullptr;
        // Both of them have the unique id of the parent as the key
        cocos2d::CCDictionary* children = nullptr;
        cocos2d::CCDictionary* centers  = nullptr;

        inline cocos2d::CCArray* getChildren(GameObject* parent) const {
            return children ? static_cast<cocos2d::CCArray*>(children->objectForKey(parent->m_uniqueID)) : nullptr;
        }

        inline GameObject* getCenter(GameObject* parent) const {
            return centers ? static_cast<GameObject*>(centers->objectForKey(parent->m_uniqueID)) : nullptr;
        }
    };

    /*
        'unsupportedGroups' are the ones that no object drawn
        by the GPU is allowed to be affected by.
    */
    void find(GJBaseGameLayer* layer, const GroupSet& areaGroups, const GroupSet& unsupportedGroups);

    // Returns nullptr if the object isn't affected by anything
    const Entry* getEntry(GameObject* object) const;

    bool isSupported(GameObject* object) const;

    // Whether there are effects that affect every object of the group on its own
    inline bool isTargeted(GroupID groupId) const {
        return groupId > 0 && groupId < GROUP_ID_COUNT && plainGroups[groupId];
    }

    // Whether anything could happen to the object at all
    bool isAffected(GameObject* object) const;

    inline const std::vector<Entry>& getEntries() const { return entries; }

    inline const std::vector<ObjectLists>& getObjectLists() const { return objectLists; }

    // Every target of a class
    std::vector<Target> getTargets(ClassIndex areaClass) const;

    /*
        The visuals of a cluster only change if its parent is visible.
        So if the game still draws a part of it, it needs the parent too.
    */
    void addLiveObject(const Entry& entry);

    inline bool isParentOfLiveObject(GameObject* object) const { return liveParents.contains(object); }

private:
    void addTarget(
        GameObject* object,
        const Target& target,
        GameObject* parent,
        GameObject* center,
        bool isSupported
    );

    void checkClusters(const GroupSet& unsupportedGroups);

private:
    std::vector<Entry> entries;
    // Index of an entry plus one by the unique id of the object
    std::vector<u32> entryIndices;

    std::vector<ObjectLists> objectLists;

    // A class is another class with one more target
    struct Class {
        ClassIndex previous = 0;
        Target target;
    };

    std::vector<Class> classes;
    std::map<std::pair<ClassIndex, Target>, ClassIndex> classIndices;

    // Groups that have at least one target without any clusters
    GroupSet plainGroups;

    ObjectSet liveParents;
};
