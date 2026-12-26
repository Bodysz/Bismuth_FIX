#pragma once

#include <Geode/Geode.hpp>
#include <common.hpp>
#include "GroupManager.hpp"

/*
    The game is still in charge of everything that triggers do. This
    keeps an eye on it and applies the same thing to the objects that
    the game doesn't move anymore.
*/
class TriggerTracker {
public:
    TriggerTracker(GJBaseGameLayer* layer, GroupManager& groupManager);

    // Has to be called after the game has moved everything
    void applyMoveActions();

    void applyFollowActions();

    void beginRotations();
    void endRotations();

    void beginTransforms();
    void endTransforms();

    /*
        The game asks for these for every command it applies. A command
        is a rotation or a transform, depending on what has begun.
    */
    void onClaimRotation(int targetId, int centerId, float rotation, float offset);
    void onClaimMove(int groupId, const cocos2d::CCPoint& move);

private:
    enum class Stage {
        NONE,
        ROTATIONS,
        TRANSFORMS
    };

    struct PendingCommand {
        int targetId;
        glm::dvec2 center;
        glm::dvec2 move;
        float rotation;
        float objectRotation;
        bool isOnlyMoving;
    };

    // Transforms that don't have a center only change the size of objects
    void applyScales();

    void applyPendingTransform();

    // Finds out which command the game is currently busy with
    GroupCommandObject2* findNextTransform(int targetId, int centerId);

    cocos2d::CCAffineTransform getAreaTransform() const;

private:
    GJBaseGameLayer* layer;
    GroupManager& groupManager;

    Stage stage = Stage::NONE;
    std::optional<PendingCommand> pending;
    usize nextTransform = 0;
};
