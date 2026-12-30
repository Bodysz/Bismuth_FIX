#pragma once

#include <Geode/binding/GameObject.hpp>
#include <common.hpp>
#include <span>
#include <unordered_map>
#include "Buffer.hpp"
#include "../../resources/shaders/headers/shared.h"

/*
    Objects can have up to 10 group ids. Alpha, move, rotate
    and scale triggers can then change opacity or transformation
    depending on which group id they target.
    
    In GD, this is done by keeping track of the opacity and
    transformation of every object. And when a trigger gets
    triggered, it goes through every object with the target
    group id and applies these properties.

    But, we're going to do it differently.

    We are going to get every combination of group ids of all
    the objects. We then keep track of opacity and transformation
    per group combination rather than per object. In the case
    of a trigger. The properties of that trigger get only applied
    to the group combination that contains the target group id.

    The state of every group combination is then sent to the shader
    to be applied to every object in parallel.

    To do that, every group combination is assigned an index.
*/

using GroupID = i16;
using GroupCombinationIndex = u32;

#define GROUP_ID_COUNT 10000

PackedHSV packHSV(const cocos2d::ccHSVValue& hsv);

struct GroupCombination {
    // Sorted from low to high, unused places are 0
    std::array<GroupID, 10> ids = {};

    /*
        The game keeps two versions of the movement of a group. One is meant
        for objects that get used by other triggers and is applied every step,
        the other one is for everything else and is applied once per frame.
    */
    bool isStatic = false;

    // Class of all the area targets, see AreaTargets
    u32 areaClass = 0;

    GroupCombination() = default;
    GroupCombination(GameObject* object, bool isStatic, u32 areaClass = 0);

    std::span<const GroupID> getIds() const;

    bool operator==(const GroupCombination&) const = default;
};

template <>
struct std::hash<GroupCombination> {
    std::size_t operator()(const GroupCombination& comb) const noexcept;
};

/*
    This is GroupCombinationState but with enough precision
    to have thousands of small movements added to it.
*/
struct GroupTransformState {
    glm::dmat2 positionalTransform = glm::dmat2(1.0);
    glm::dmat2 localTransform      = glm::dmat2(1.0);
    glm::dmat2 scaleTransform      = glm::dmat2(1.0);
    glm::dvec2 offset      = glm::dvec2(0.0);
    glm::dvec2 objectScale = glm::dvec2(1.0);

    /*
        What the game has as the angle of an object for every start angle. These need
        to have the same rounding errors. They aren't a number if the angle isn't known.
    */
    std::array<float, START_ANGLE_COUNT> angles;
    // In degrees, since the game worked out the angles for the last time
    float rotation = 0.0f;

    GroupTransformState();

    void addAngle(float angle);
    void forgetAngles();
    u32 getDirections() const;
};

// Which one of the angles above it is starting from 1, or 0 if it's something else
u32 getStartAngleIndex(float angle);

class GroupManager {
public:
    /*
        Objects with the same group ids always have
        the same group combination index
    */
    GroupCombinationIndex addObject(GameObject* object, bool isStatic, u32 areaClass = 0);

    // Has to be called after all the objects have been added
    void finish();

    inline u32 getGroupCombinationCount() const { return groupCombinations.size(); }

    inline const std::vector<GroupCombination>& getGroupCombinations() const { return groupCombinations; }

    // Which area effects are applied to a group combination, this can't change while playing
    void setAreaClass(GroupCombinationIndex index, u32 areaClass);

    void bindBuffers();

    // Sends everything that changed to the GPU. Positions are the most accurate around the focus.
    void updateBuffers(GJEffectManager* effectManager, const glm::dvec2& focus);

    void storeCheckpoint(CheckpointObject* checkpoint);

    void restoreCheckpoint(CheckpointObject* checkpoint, GJEffectManager* effectManager);

    void removeCheckpoint(CheckpointObject* checkpoint);

    //// TRIGGER ACTIONS ////

    void moveGroup(GroupID groupId, double deltaX, double deltaY);

    void moveGroup(GroupID groupId, const glm::dvec2& staticDelta, const glm::dvec2& optimizedDelta);

    void rotateGroup(GroupID groupId, double angle);

    void rotateGroupAround(
        GroupID groupId,
        const glm::dvec2& center,
        const glm::dvec2& extraMove,
        double angle,
        double objectAngle
    );

    /*
        The transform is applied to the distance between the
        object and the center, just like how the game does it.
    */
    void transformGroupAround(
        GroupID groupId,
        const glm::dvec2& center,
        const glm::dvec2& extraMove,
        const cocos2d::CCAffineTransform& transform
    );

    // Same as above, but leaves the scale of the objects alone
    void moveGroupAround(
        GroupID groupId,
        const glm::dvec2& center,
        const glm::dvec2& extraMove,
        const cocos2d::CCAffineTransform& transform,
        double objectAngle
    );

    void scaleGroup(GroupID groupId, double scaleX, double scaleY);

    //// RESET ////

    void resetGroupStates();

private:
    std::span<const GroupCombinationIndex> getCombinationsOfGroup(GroupID groupId) const;

    // Things that can be different from what the GPU has
    enum Change : u8 {
        CHANGE_TRANSFORM = 1,
        CHANGE_OPACITY   = 2,
        CHANGE_OTHER     = 4
    };

    inline void markChanged(GroupCombinationIndex index, Change change) {
        if (changes[index] == 0)
            changedCombinations.push_back(index);
        changes[index] |= change;
    }

    void updateOpacities(GJEffectManager* effectManager);

    void uploadChanges(const glm::dvec2& focus);

    void updatePulseEntries(GJEffectManager* effectManager);

private:
    std::unordered_map<GroupCombination, GroupCombinationIndex> groupCombinationIndicies;
    std::vector<GroupCombination> groupCombinations;
    // Objects that were placed together are often in the same groups
    GroupCombinationIndex lastCombination = 0;

    /*
        Every group combination a group is part of. This is one big list
        that is ordered by group id. The first list tells where the
        combinations of a group start in the second one.
    */
    std::vector<u32> groupCombinationStarts;
    std::vector<GroupCombinationIndex> groupCombinationList;

    // Every group that is used by at least one object, from low to high
    std::vector<GroupID> usedGroups;

    //// VARIABLES OF THE CURRENT GROUP STATES ////

    std::vector<GroupTransformState> transformStates;
    std::vector<GroupCombinationState> groupStates;
    UPtr<Buffer> groupStateBuffer = nullptr;

    std::vector<u8> changes;
    std::vector<GroupCombinationIndex> changedCombinations;

    std::vector<float> groupOpacities;
    // The part of the opacity that comes from alpha triggers
    std::vector<float> triggerOpacities;
    std::vector<GroupID> transparentGroups;

    std::vector<PulseEntry> pulseEntries;
    std::vector<GroupCombinationIndex> pulsingCombinations;
    UPtr<Buffer> pulseEntryBuffer = nullptr;

    //// CHECKPOINT STORAGE ////

    std::unordered_map<CheckpointObject*, std::vector<GroupTransformState>> storedCheckpoints;
};
