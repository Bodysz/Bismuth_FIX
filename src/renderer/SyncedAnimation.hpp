#pragma once

#include <common.hpp>
#include <optional>
#include <Geode/binding/EnhancedGameObject.hpp>

/*
    Some objects keep on showing a couple of images one after the other.
    The game picks the image by looking at how long the level has been going
    on, so that is something the GPU can do as well.
*/
struct SyncedAnimation {
    u32 imageCount = 1;
    // How long an image is shown in seconds
    float imageTime = 1.0f;
    u32 startImage = 0;
    bool isReversed = false;

    // Doesn't return anything if only the game knows how to do this one
    static std::optional<SyncedAnimation> find(EnhancedGameObject* object);

    // Changes all the sprites of the object to the ones it has when showing this image
    static void showImage(EnhancedGameObject* object, u32 image);

    // Whether the object ever shows something else than its first image
    inline bool isMoving() const { return imageCount > 1; }
};
