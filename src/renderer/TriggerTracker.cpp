#include "TriggerTracker.hpp"

#include <Geode/binding/CCMoveCNode.hpp>
#include <Geode/binding/GJEffectManager.hpp>
#include <Geode/binding/GroupCommandObject2.hpp>

using namespace geode::prelude;

// The game never lets anything get smaller than this
#define MIN_SCALE 0.01

TriggerTracker::TriggerTracker(GJBaseGameLayer* layer, GroupManager& groupManager)
    : layer(layer), groupManager(groupManager) {}

//// MOVING ////

void TriggerTracker::applyMoveActions() {
    for (auto node : layer->m_effectManager->m_moveActionVector) {
        if (node->m_unk0d0)
            continue;

        // The game also rounds these
        groupManager.moveGroup(
            node->getTag(),
            glm::dvec2((float)node->m_moveX, (float)node->m_moveY),
            glm::dvec2((float)node->m_optimizedMoveX, (float)node->m_optimizedMoveY)
        );
    }
}

void TriggerTracker::applyFollowActions() {
    for (auto node : layer->m_effectManager->m_followActionVector) {
        // The game doesn't update the movement if there's nothing to follow
        if (layer->tryGetMainObject(node->m_centerGroupID))
            groupManager.moveGroup(node->getTag(), node->m_moveX, node->m_moveY);
    }
}

//// ROTATING ////

void TriggerTracker::beginRotations() {
    stage = Stage::ROTATIONS;
    pending.reset();
}

void TriggerTracker::endRotations() {
    stage = Stage::NONE;
    pending.reset();
}

void TriggerTracker::onClaimRotation(int targetId, int centerId, float rotation, float offset) {
    if (stage == Stage::NONE)
        return;

    if (stage == Stage::TRANSFORMS)
        applyPendingTransform();

    auto center = layer->tryGetMainObject(centerId);
    if (!center) {
        if (stage == Stage::ROTATIONS)
            groupManager.rotateGroup(targetId, offset);
        return;
    }

    pending = PendingCommand {
        .targetId       = targetId,
        .center         = glm::dvec2(ccPointToGLM(center->getUnmodifiedPosition())),
        .move           = glm::dvec2(0.0),
        .rotation       = rotation,
        .objectRotation = offset,
        .isOnlyMoving   = false
    };

    if (stage == Stage::TRANSFORMS) {
        auto command = findNextTransform(targetId, centerId);
        pending->isOnlyMoving = command && command->m_onlyMove;
    }
}

void TriggerTracker::onClaimMove(int groupId, const CCPoint& move) {
    if (!pending.has_value() || pending->targetId != groupId)
        return;

    pending->move = glm::dvec2(ccPointToGLM(move));

    // For transforms, the game still has to calculate the actual transform
    if (stage == Stage::ROTATIONS) {
        groupManager.rotateGroupAround(
            groupId,
            pending->center,
            pending->move,
            pending->rotation,
            pending->objectRotation
        );
        pending.reset();
    }
}

//// TRANSFORMING ////

void TriggerTracker::beginTransforms() {
    applyScales();

    stage = Stage::TRANSFORMS;
    nextTransform = 0;
    pending.reset();
}

void TriggerTracker::endTransforms() {
    applyPendingTransform();
    stage = Stage::NONE;
}

struct TransformProgress {
    double before;
    double after;
    bool isActive;
};

static TransformProgress getTransformProgress(GJBaseGameLayer* layer, GroupCommandObject2* command) {
    auto staticObjects = layer->getStaticGroup(command->m_targetGroupID);
    bool isStatic = staticObjects && staticObjects->count() > 0;

    double before = isStatic ? command->m_someInterpValue1RelatedZero : command->m_someInterpValue2RelatedZero;
    double after  = isStatic ? command->m_someInterpValue1RelatedOne  : command->m_someInterpValue2RelatedOne;

    return { before, after, before != after || command->m_finishRelated };
}

GroupCommandObject2* TriggerTracker::findNextTransform(int targetId, int centerId) {
    const auto& commands = layer->m_effectManager->m_transformActionVector;

    while (nextTransform < commands.size()) {
        auto command = commands[nextTransform++];
        if (
            command->m_targetGroupID == targetId &&
            command->m_centerGroupID == centerId &&
            getTransformProgress(layer, command).isActive
        ) {
            return command;
        }
    }

    return nullptr;
}

/*
    The game puts together the transform with a couple of nodes that
    are inside of each other. These nodes are left the way they are
    until the next command. The object layer is not a part of this.
*/
CCAffineTransform TriggerTracker::getAreaTransform() const {
    CCNode* node = layer->m_areaRotateNode;
    auto transform = node->nodeToParentTransform();

    for (node = node->getParent(); node && node != layer->m_objectLayer; node = node->getParent())
        transform = CCAffineTransformConcat(transform, node->nodeToParentTransform());

    return transform;
}

void TriggerTracker::applyPendingTransform() {
    if (!pending.has_value())
        return;

    auto transform = getAreaTransform();

    if (pending->isOnlyMoving) {
        groupManager.moveGroupAround(
            pending->targetId,
            pending->center,
            pending->move,
            transform,
            pending->objectRotation
        );
    } else
        groupManager.transformGroupAround(pending->targetId, pending->center, pending->move, transform);

    pending.reset();
}

static double limitScale(double scale) {
    if (std::abs(scale) >= MIN_SCALE)
        return scale;
    return scale < 0.0 ? -MIN_SCALE : MIN_SCALE;
}

void TriggerTracker::applyScales() {
    for (auto command : layer->m_effectManager->m_transformActionVector) {
        if (command->m_onlyMove || layer->tryGetMainObject(command->m_centerGroupID))
            continue;

        auto progress = getTransformProgress(layer, command);
        if (!progress.isActive)
            continue;

        glm::dvec2 target = { command->m_targetScaleX, command->m_targetScaleY };
        glm::dvec2 after  = (target - 1.0) * progress.after  + 1.0;
        glm::dvec2 before = (target - 1.0) * progress.before + 1.0;

        // Relative scaling comes with its own starting point
        if (command->m_someInterpValue1Related != 0.0)
            before = { command->m_someInterpValue1Related, command->m_someInterpValue2Related };

        groupManager.scaleGroup(
            command->m_targetGroupID,
            limitScale(after.x) / limitScale(before.x),
            limitScale(after.y) / limitScale(before.y)
        );
    }
}
