#pragma once

#include <Geode/Geode.hpp>
#include <common.hpp>
#include "ObjectClassifier.hpp"
#include "ObjectSet.hpp"

/*
    Decorations that are drawn by the GPU don't have to be moved,
    rotated, toggled or looked at by the game anymore. This takes
    them out of all the lists the game goes through while playing.

    This should never change how the level plays. So objects that
    something else depends on always stay in their groups.
*/
class LevelReducer {
public:
    LevelReducer(PlayLayer* layer, const ObjectClassifier& classifier);

    void removeObject(GameObject* object);

    // Has to be called after all the objects have been removed
    void finish();

    inline u32 getRemovedCount() const { return removedCount; }

    // Whether there is nothing left in the game that could change the object
    inline bool isUntouched(GameObject* object) const {
        return removedObjects.contains(object) && !exceptions.contains(object);
    }

private:
    /*
        Area triggers move clusters of objects together with their
        parent, so it has to stay as long as anything else is left.
    */
    void keepParents();

    bool hasRemainingChildren(const AreaTargets::ObjectLists& list, GameObject* parent) const;

    void removeFromSections();

    void reduceGroup(usize groupId);

    void reduceAreaTargets();

private:
    PlayLayer* layer;
    const ObjectClassifier& classifier;

    // Everything that doesn't have to be drawn by the game
    std::vector<GameObject*> objects;

    // Everything that the game doesn't even have to know the position of
    ObjectSet removedObjects;

    // The ones that are still in a group because it would be too small otherwise
    ObjectSet exceptions;
    u32 removedCount = 0;
};
