#include "SpriteOutlines.hpp"
#include "Buffer.hpp"
#include "Shader.hpp"
#include "../../resources/shaders/headers/shared.h"

#include <algorithm>
#include <bit>
#include <map>
#include <optional>
#include <unordered_map>

using namespace geode::prelude;

using Points = std::vector<glm::vec2>;

/*
    Pixels are blurred into the ones next to them when they are drawn, half a pixel
    is as far as this goes. The rest of it makes up for inaccuracies of the GPU.
*/
#define PIXEL_MARGIN (0.5f + 0.125f)

#define MAX_CORNERS 6

// Corners are removed for free if the shape only gets this much bigger, relative to the sprite
#define FREE_CORNER_AREA 0.01f

// Not worth it if there is less than this to be left out
#define MIN_SAVED_AREA 0.12f

static float cross(const glm::vec2& a, const glm::vec2& b) {
    return a.x * b.y - a.y * b.x;
}

static float getArea(const Points& points) {
    float area = 0.0f;
    for (usize i = 0; i < points.size(); i++)
        area += cross(points[i], points[(i + 1) % points.size()]);
    return std::abs(area) * 0.5f;
}

static Points getConvexHull(Points points) {
    std::sort(points.begin(), points.end(), [](const auto& a, const auto& b) {
        return a.x != b.x ? a.x < b.x : a.y < b.y;
    });
    points.erase(std::unique(points.begin(), points.end()), points.end());

    if (points.size() < 3)
        return {};

    Points hull;

    auto addSide = [&](auto begin, auto end) {
        usize sideStart = hull.size();
        for (auto it = begin; it != end; it++) {
            while (
                hull.size() >= sideStart + 2 &&
                cross(hull.back() - hull[hull.size() - 2], *it - hull.back()) <= 0.0f
            ) {
                hull.pop_back();
            }
            hull.push_back(*it);
        }
        // The next side starts with this one
        hull.pop_back();
    };

    addSide(points.begin(), points.end());
    addSide(points.rbegin(), points.rend());
    return hull;
}

// Removes everything that is outside of the sprite
static Points clipToSize(Points points, const glm::vec2& size) {
    for (int side = 0; side < 4; side++) {
        int axis    = side & 1;
        bool isHigh = side & 2;

        auto distance = [&](const glm::vec2& point) {
            return isHigh ? size[axis] - point[axis] : point[axis];
        };

        Points clipped;
        for (usize i = 0; i < points.size(); i++) {
            const auto& current = points[i];
            const auto& next    = points[(i + 1) % points.size()];
            float currentDistance = distance(current);
            float nextDistance    = distance(next);

            if (currentDistance >= 0.0f)
                clipped.push_back(current);

            if ((currentDistance >= 0.0f) != (nextDistance >= 0.0f)) {
                auto point = current + (next - current) * (currentDistance / (currentDistance - nextDistance));
                // This has to be exactly on the edge
                point[axis] = isHigh ? size[axis] : 0.0f;
                clipped.push_back(point);
            }
        }
        points = std::move(clipped);
    }
    return points;
}

/*
    Every step removes an edge by making the ones next to it longer
    until they meet, so the shape can only ever get bigger.
*/
static void removeCorners(Points& points, const glm::vec2& size) {
    float freeArea = size.x * size.y * FREE_CORNER_AREA;

    while (points.size() > 3) {
        usize count = points.size();
        usize best  = count;
        float bestArea = INFINITY;
        glm::vec2 bestPoint;

        for (usize i = 0; i < count; i++) {
            const auto& a = points[(i + count - 1) % count];
            const auto& b = points[i];
            const auto& c = points[(i + 1) % count];
            const auto& d = points[(i + 2) % count];

            auto before = b - a;
            auto after  = c - d;
            float determinant = cross(before, after);
            // They are never going to meet on this side
            if (determinant >= -1e-4f)
                continue;

            auto point = b + before * (cross(c - b, after) / determinant);
            if (point.x < 0.0f || point.y < 0.0f || point.x > size.x || point.y > size.y)
                continue;

            float area = std::abs(cross(c - b, point - b)) * 0.5f;
            if (area < bestArea) {
                best      = i;
                bestArea  = area;
                bestPoint = point;
            }
        }

        if (best == count || (count <= MAX_CORNERS && bestArea > freeArea))
            return;

        points[best] = bestPoint;
        points.erase(points.begin() + (best + 1) % count);
    }
}

//// TEXTURES ////

// Which pixels of a texture can be seen
class VisiblePixels {
public:
    void load(CCTexture2D* texture, Shader* shader);

    // Returns the first one and the one after the last one, or nothing if the row is empty
    std::optional<std::pair<i32, i32>> findInRow(i32 y, i32 start, i32 end) const;

private:
    usize wordsPerRow = 0;
    // One bit for every pixel
    std::vector<u64> bits;
};

struct TextureShapes {
    u32 name = 0;
    bool isReadable = false;
    VisiblePixels pixels;
    // By position, size and rotation on the texture
    std::map<std::array<float, 5>, Points> shapes;
};

// Never gets destroyed, the textures could already be gone when the game closes
static auto& textures = *new std::unordered_map<CCTexture2D*, TextureShapes>;

void VisiblePixels::load(CCTexture2D* texture, Shader* shader) {
    u32 width  = texture->getPixelsWide();
    u32 height = texture->getPixelsHigh();

    wordsPerRow = (width + 63) / 64;
    bits.resize(wordsPerRow * height);

    // The shader works with 32 bits at a time
    u32 shaderWordsPerRow = wordsPerRow * 2;
    usize size = bits.size() * sizeof(u64);

    auto buffer = Buffer::createGPUExclusive("PixelBuffer", size);
    buffer->bindAsStorageBuffer(PIXEL_BUFFER_BINDING);

    ccGLBindTexture2D(texture->getName());
    shader->setInt("u_texture", 0);
    shader->setUInt("u_wordsPerRow", shaderWordsPerRow);

    glDispatchCompute(
        (shaderWordsPerRow + PIXEL_GROUP_SIZE - 1) / PIXEL_GROUP_SIZE,
        (height + PIXEL_GROUP_SIZE - 1) / PIXEL_GROUP_SIZE,
        1
    );
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);

    buffer->read(bits.data(), size);
}

std::optional<std::pair<i32, i32>> VisiblePixels::findInRow(i32 y, i32 start, i32 end) const {
    auto row = bits.data() + y * wordsPerRow;
    i32 firstWord = start / 64;
    i32 lastWord  = (end - 1) / 64;

    auto getWord = [&](i32 index) {
        u64 word = row[index];
        if (index == firstWord) word &= ~0ull << (start % 64);
        if (index == lastWord)  word &= ~0ull >> (63 - (end - 1) % 64);
        return word;
    };

    i32 first = firstWord;
    while (first <= lastWord && getWord(first) == 0) first++;
    if (first > lastWord)
        return std::nullopt;

    i32 last = lastWord;
    while (getWord(last) == 0) last--;

    return std::pair {
        first * 64 + std::countr_zero(getWord(first)),
        last  * 64 + 64 - std::countl_zero(getWord(last))
    };
}

// Other filters blur the pixels a lot further
static bool isFilterSupported(CCTexture2D* texture) {
    i32 filter = 0;
    ccGLBindTexture2D(texture->getName());
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &filter);
    return filter == GL_LINEAR || filter == GL_NEAREST;
}

SpriteOutlines::SpriteOutlines() {
    // Textures get replaced when changing the quality or the texture pack
    std::erase_if(textures, [](const auto& entry) {
        auto texture = entry.first;
        if (texture->retainCount() > 1 && texture->getName() == entry.second.name)
            return false;

        texture->release();
        return true;
    });
}

Shader* SpriteOutlines::getPixelShader() {
    // Most of the time, all the textures are already known
    if (!hasLoadedShader) {
        hasLoadedShader = true;
        pixelShader = Shader::createCompute("visiblePixels.comp");
    }
    return pixelShader.get();
}

//// SHAPES ////

// Finds the pixels in this area that can be seen and puts a convex shape around them
static Points findVisibleArea(const VisiblePixels& pixels, const glm::ivec2& start, const glm::ivec2& end) {
    // Going from one row to the next one, only the pixels at the ends could be corners
    Points leftSide, rightSide;

    auto addPoint = [](Points& side, const glm::vec2& point, float direction) {
        while (
            side.size() >= 2 &&
            cross(side.back() - side[side.size() - 2], point - side.back()) * direction <= 0.0f
        ) {
            side.pop_back();
        }
        side.push_back(point);
    };

    i32 previousLeft  = INT32_MAX;
    i32 previousRight = INT32_MIN;

    for (i32 y = start.y; y <= end.y; y++) {
        i32 left  = INT32_MAX;
        i32 right = INT32_MIN;

        if (y < end.y) {
            if (auto range = pixels.findInRow(y, start.x, end.x))
                std::tie(left, right) = *range;
        }

        i32 lineLeft  = std::min(left, previousLeft);
        i32 lineRight = std::max(right, previousRight);
        previousLeft  = left;
        previousRight = right;

        if (lineLeft < lineRight) {
            addPoint(leftSide,  glm::vec2(lineLeft,  y), -1.0f);
            addPoint(rightSide, glm::vec2(lineRight, y),  1.0f);
        }
    }

    Points points;
    for (const auto& side : { std::cref(leftSide), std::cref(rightSide) }) {
        for (const auto& point : side.get()) {
            for (float x : { -PIXEL_MARGIN, PIXEL_MARGIN }) {
                for (float y : { -PIXEL_MARGIN, PIXEL_MARGIN })
                    points.push_back(point + glm::vec2(x, y));
            }
        }
    }

    return getConvexHull(std::move(points));
}

static Points createShape(CCSprite* sprite, const VisiblePixels& pixels) {
    auto texture = sprite->getTexture();
    auto rect    = sprite->getTextureRect();
    float scale  = CCDirector::get()->getContentScaleFactor();

    bool isRotated    = sprite->isTextureRectRotated();
    glm::vec2 origin  = glm::vec2(rect.origin.x, rect.origin.y) * scale;
    glm::vec2 size    = glm::vec2(rect.size.width, rect.size.height) * scale;
    glm::vec2 covered = isRotated ? glm::vec2(size.y, size.x) : size;

    // The pixels right next to the sprite can be seen a little bit as well
    glm::ivec2 textureSize = { (i32)texture->getPixelsWide(), (i32)texture->getPixelsHigh() };
    glm::ivec2 start = glm::max(glm::ivec2(glm::floor(origin)) - 1, glm::ivec2(0));
    glm::ivec2 end   = glm::min(glm::ivec2(glm::ceil(origin + covered)) + 1, textureSize);

    if (size.x < 1.0f || size.y < 1.0f || start.x >= end.x || start.y >= end.y)
        return {};

    auto points = findVisibleArea(pixels, start, end);
    for (auto& point : points) {
        point -= origin;
        // The first row of the texture is at the top
        point = isRotated ? glm::vec2(point.y, point.x) : glm::vec2(point.x, size.y - point.y);
    }

    // Turning it around changes the direction of the corners
    std::reverse(points.begin(), points.end());

    points = clipToSize(std::move(points), size);
    if (points.size() < 3)
        return {};

    removeCorners(points, size);

    if (getArea(points) > size.x * size.y * (1.0f - MIN_SAVED_AREA))
        return {};

    for (auto& point : points)
        point = glm::min(point / size, glm::vec2(1.0f));
    return points;
}

const Points& SpriteOutlines::find(CCSprite* sprite) {
    static const Points NOTHING;

    auto texture = sprite->getTexture();
    auto [entry, isNew] = textures.try_emplace(texture);
    auto& [name, isReadable, pixels, shapes] = entry->second;

    if (isNew) {
        texture->retain();
        name = texture->getName();

        auto shader = isFilterSupported(texture) ? getPixelShader() : nullptr;
        if (shader) {
            pixels.load(texture, shader);
            isReadable = true;
        }
    }

    if (!isReadable)
        return NOTHING;

    auto rect = sprite->getTextureRect();
    std::array<float, 5> key = {
        rect.origin.x, rect.origin.y,
        rect.size.width, rect.size.height,
        sprite->isTextureRectRotated() ? 1.0f : 0.0f
    };

    auto it = shapes.find(key);
    if (it == shapes.end())
        it = shapes.emplace(key, createShape(sprite, pixels)).first;
    return it->second;
}
