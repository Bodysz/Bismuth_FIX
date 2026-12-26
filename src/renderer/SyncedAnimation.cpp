#include "SyncedAnimation.hpp"
#include "../../resources/shaders/headers/shared.h"

#include <Geode/binding/GameManager.hpp>

using namespace geode::prelude;

// Picks its images randomly
#define RANDOM_SPARK_OBJECT_ID 1697

// Changes the size and opacity of its children instead of showing images
#define FIRST_RING_OBJECT_ID 1839
#define LAST_RING_OBJECT_ID  1842

std::optional<SyncedAnimation> SyncedAnimation::find(EnhancedGameObject* object) {
    int id = object->m_objectID;

    if (
        object->m_usesSpecialAnimation ||
        object->m_animateOnTrigger ||
        object->m_hasUniqueCoin ||
        object->getHasRotateAction() ||
        id == RANDOM_SPARK_OBJECT_ID ||
        (id >= FIRST_RING_OBJECT_ID && id <= LAST_RING_OBJECT_ID)
    ) {
        return std::nullopt;
    }

    if (
        object->m_frames < 1 ||
        object->m_frames > SPRITE_MAX_IMAGE_COUNT ||
        !std::isfinite(object->m_frameTime) ||
        object->m_frameTime <= 0.0f
    ) {
        return std::nullopt;
    }

    auto images = typeinfo_cast<CCArray*>(GameManager::get()->m_mainFramesForAnimation->objectForKey(id));
    if (!images || images->count() < (u32)object->m_frames)
        return std::nullopt;

    bool isStatic = object->m_singleFrame > 0 && !object->m_animationOffset;

    // Some objects disappear for a random amount of time after their last image.
    // The bindings have the wrong name for this.
    bool hasPauses = object->m_visible;
    if (hasPauses && !isStatic)
        return std::nullopt;

    SyncedAnimation ret;
    ret.imageCount = object->m_frames;
    ret.imageTime  = object->m_frameTime;
    ret.isReversed = object->m_animationShouldUseSpeed && object->m_animationSpeed < 0.0f;

    if (object->m_singleFrame <= 0)
        return ret;

    if (!isStatic) {
        ret.startImage = object->m_singleFrame % ret.imageCount;
        return ret;
    }

    // This one always shows the same image. A pause counts as an image too.
    u32 count = ret.imageCount + (hasPauses ? 1 : 0);
    u32 image = (object->m_singleFrame - 1) % count;
    if (ret.isReversed)
        image = count - 1 - image;

    if (image >= ret.imageCount)
        return std::nullopt;

    ret.imageCount = 1;
    ret.startImage = image;
    return ret;
}

void SyncedAnimation::showImage(EnhancedGameObject* object, u32 image) {
    // Nothing happens if the game thinks that the image is already there
    object->m_maybeAnimationVariableXInt = 0;
    object->updateSyncedAnimation(0.0f, image + 1);
}
