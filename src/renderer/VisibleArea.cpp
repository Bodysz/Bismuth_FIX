#include "VisibleArea.hpp"

// Matrices only have so much precision left at the end of a long level
#define EDGE_MARGIN 1.0

#define MIN_DETERMINANT 1e-12

VisibleArea::VisibleArea(const kmMat4& mvp) {
    const float* m = mvp.mat;

    // The level is flat, so everything in it is at the same distance
    double w = m[15];
    if (m[3] != 0.0f || m[7] != 0.0f || !(w > 0.0))
        return;

    // How far something is to the right and to the top of the image, from -1 to 1
    auto rowX   = glm::dvec2(m[0],  m[4])  / w;
    auto rowY   = glm::dvec2(m[1],  m[5])  / w;
    auto offset = glm::dvec2(m[12], m[13]) / w;

    double determinant = rowX.x * rowY.y - rowX.y * rowY.x;
    if (!(std::abs(determinant) > MIN_DETERMINANT))
        return;

    auto lengths = glm::dvec2(glm::length(rowX), glm::length(rowY));
    auto edges   = -1.0 - offset - EDGE_MARGIN * lengths;

    position = glm::vec2(
        (edges.x * rowY.y - edges.y * rowX.y) / determinant,
        (edges.y * rowX.x - edges.x * rowY.x) / determinant
    );

    right = glm::vec2(rowX / lengths.x);
    up    = glm::vec2(rowY / lengths.y);
    size  = glm::vec2(2.0 / lengths + 2.0 * EDGE_MARGIN);
}

// From the distance to the left and bottom edge
glm::vec2 VisibleArea::getCorner(float x, float y) const {
    float determinant = right.x * up.y - right.y * up.x;

    return position + glm::vec2(
        x * up.y - y * right.y,
        y * right.x - x * up.x
    ) / determinant;
}

glm::vec4 VisibleArea::getExcess(const VisibleArea& other) const {
    auto low  = glm::vec2(0.0f);
    auto high = size;

    const auto& otherSize = other.size;
    std::array<glm::vec2, 4> corners = {
        other.position,
        other.getCorner(otherSize.x, 0.0f),
        other.getCorner(0.0f, otherSize.y),
        other.getCorner(otherSize.x, otherSize.y)
    };

    for (const auto& corner : corners) {
        auto offset   = corner - position;
        auto distance = glm::vec2(glm::dot(right, offset), glm::dot(up, offset));
        low  = glm::min(low,  distance);
        high = glm::max(high, distance);
    }

    return glm::vec4(-low, high - size) / glm::vec4(size, size);
}

void VisibleArea::grow(const glm::vec4& amount) {
    auto low  = glm::vec2(amount.x, amount.y) * size;
    auto high = glm::vec2(amount.z, amount.w) * size;

    position = getCorner(-low.x, -low.y);
    size    += low + high;
}
