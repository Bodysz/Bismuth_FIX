#pragma once

#include <Geode/Geode.hpp>
#include <common.hpp>
#include <bitset>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include "AreaTargets.hpp"
#include "BatchNodeTable.hpp"
#include "GroupManager.hpp"
#include "../../resources/shaders/headers/shared.h"

/*
    Decides which objects can be handed over to the GPU and
    which ones still need the game to do something with them.
*/
class ObjectClassifier {
public:
    ObjectClassifier(PlayLayer* layer, BatchNodeTable& nodeTable);

    // Whether this object is something that gets drawn while playing
    bool isDrawable(GameObject* object);

    // Whether the GPU knows how to do everything this object does
    bool isSupported(GameObject* object);

    /*
        Whether something in the level could want to know
        the current position of this object
    */
    bool isPositionUsed(GameObject* object) const;

    // How area triggers affect every object
    inline const AreaTargets& getAreaTargets() const { return areaTargets; }

private:
    enum class Kind {
        SIMPLE,
        ENHANCED,
        TRIGGER,
        SPECIAL
    };

    // Triggers that have groups nothing else has
    enum class TriggerKind {
        FOLLOW,
        GRADIENT,
        SFX,
        CHECKPOINT,
        KEYFRAME,
        ENHANCED,
        OTHER
    };

    Kind getKind(GameObject* object);

    TriggerKind getTriggerKind(EffectGameObject* trigger);
    static TriggerKind findTriggerKind(EffectGameObject* trigger);

    void findSpecialGroups();

    void findAreaTargets();

    void addTrigger(EffectGameObject* trigger);

    void addPositionTargets(std::initializer_list<int> ids);

    // Leaves groups to the game that lose too much of their precision while turning or scaling
    void addDriftingGroup(EffectGameObject* trigger);
    float getGroupRadius(int id, cocos2d::CCPoint center);
    // Something that rotates or scales a group
    struct GroupChange {
        float position;
        float drift;
        glm::vec2 growth;
    };

    static float getHighestDrift(std::vector<GroupChange>& changes);

    void findDriftingGroups();

    // Whether the GPU can show all the images of an animated object
    bool isAnimationSupported(EnhancedGameObject* object);

    bool isInGroup(GameObject* object, const std::bitset<GROUP_ID_COUNT>& groups) const;

    static bool hasOnlySprites(cocos2d::CCSprite* sprite);

    Kind findKind(GameObject* object, void* table);

private:
    PlayLayer* layer;
    BatchNodeTable& nodeTable;

    // All objects of the same class have the same virtual table
    std::unordered_map<void*, Kind> kinds;
    void* lastTable = nullptr;
    Kind lastKind = Kind::SPECIAL;

    std::unordered_map<void*, TriggerKind> triggerKinds;
    void* lastTriggerTable = nullptr;
    TriggerKind lastTriggerKind = TriggerKind::OTHER;

    // Whether all the images of an animated object can be used, by object id
    std::unordered_map<int, bool> usableImages;

    // Groups with objects that all have to be moved on their own
    std::bitset<GROUP_ID_COUNT> unsupportedGroups;

    AreaTargets areaTargets;

    std::unordered_set<GameObject*> usedPositions;

    // Only used while looking through the triggers
    std::set<int> areaTargetGroups;
    std::set<int> unsupportedTargets;
    std::set<int> positionTargets;
    std::bitset<GROUP_ID_COUNT> knownPositionTargets;
    std::vector<std::pair<float, int>> driftingGroups;

    struct GroupShape {
        glm::dvec2 middle;
        // The average of the squared distance to the middle
        double spread;
    };
    std::unordered_map<int, GroupShape> groupShapes;
    std::unordered_map<int, std::vector<GroupChange>> groupChanges;
};
