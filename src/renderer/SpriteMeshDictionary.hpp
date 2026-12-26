#pragma once

#include <math/ConvexList.hpp>
#include <Geode/Geode.hpp>

namespace SpriteMeshDictionary {
    /*
        Has to be called every time a level loads because
        the sprite sheets could have been reloaded.
    */
    void loadFromFile(const asp::fs::Path& path);

    // Returns nullptr if there is no special mesh for this sprite
    const ConvexList* getSpriteMeshForSprite(cocos2d::CCSprite* sprite);
};
