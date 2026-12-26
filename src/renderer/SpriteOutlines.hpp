#pragma once

#include <common.hpp>
#include <vector>
#include <Geode/Geode.hpp>
#include "Shader.hpp"

/*
    Most sprites have a lot of transparent pixels around them that take just
    as long to draw as all the others. This looks at the texture to find a
    simple shape around everything that can be seen, so the result always
    looks the same as the whole sprite, even with other textures.

    The shapes are kept for as long as the texture is in use, so that
    only the first level has to take the time to look at it.
*/
class SpriteOutlines {
public:
    SpriteOutlines();

    /*
        Returns the corners of a convex shape. The bottom left of the sprite is
        at (0, 0) and the top right at (1, 1). There won't be any corners if
        it's better to draw the whole sprite.
    */
    const std::vector<glm::vec2>& find(cocos2d::CCSprite* sprite);

private:
    // Returns nothing if the shader doesn't work
    Shader* getPixelShader();

private:
    UPtr<Shader> pixelShader;
    bool hasLoadedShader = false;
};
