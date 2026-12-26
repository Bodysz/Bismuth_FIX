#pragma once

#include <common.hpp>
#include <array>

/*
    The part of the level that ends up in the image that is being drawn.
    This is worked out from the matrix that is used for drawing, since there
    is more than just the camera to it. The game rotates the whole level
    around the center of the screen, and with shaders it draws into an
    image that can be larger than the screen.
*/
class VisibleArea {
public:
    VisibleArea() = default;
    VisibleArea(const kmMat4& mvp);

    /*
        How far another area goes past the left, bottom, right and top
        edges. This is relative to the size, so 1 would be twice as large.
    */
    glm::vec4 getExcess(const VisibleArea& other) const;

    void grow(const glm::vec4& amount);

    // The corner everything starts from
    inline const glm::vec2& getPosition() const { return position; }

    // Perpendicular to the edges
    inline const glm::vec2& getRight() const { return right; }
    inline const glm::vec2& getUp() const { return up; }

    inline const glm::vec2& getSize() const { return size; }

private:
    glm::vec2 getCorner(float x, float y) const;

private:
    // Everything is visible until it's known where the camera is
    glm::vec2 position = { -1e9f, -1e9f };
    glm::vec2 right    = { 1.0f, 0.0f };
    glm::vec2 up       = { 0.0f, 1.0f };
    glm::vec2 size     = { 2e9f, 2e9f };
};
