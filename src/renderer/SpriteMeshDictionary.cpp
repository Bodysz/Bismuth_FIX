#include "SpriteMeshDictionary.hpp"
#include "common.hpp"
#include <matjson.hpp>
#include <optional>
#include <unordered_map>

using namespace geode::prelude;

/*
    Sprites don't remember which frame they have been created with,
    but the place on the sprite sheet is enough to tell.
*/
struct FrameKey {
    CCTexture2D* texture;
    std::array<i32, 4> rect;
    bool rotated;

    FrameKey(CCTexture2D* texture, const CCRect& rect, bool rotated)
        : texture(texture), rotated(rotated)
    {
        this->rect = {
            (i32)std::lround(rect.origin.x * 8.0f),
            (i32)std::lround(rect.origin.y * 8.0f),
            (i32)std::lround(rect.size.width * 8.0f),
            (i32)std::lround(rect.size.height * 8.0f)
        };
    }

    bool operator==(const FrameKey&) const = default;
};

template <>
struct std::hash<FrameKey> {
    std::size_t operator()(const FrameKey& key) const noexcept {
        u64 hash = (u64)key.texture ^ (key.rotated ? 0x9e3779b97f4a7c15 : 0);
        for (auto value : key.rect)
            hash = (hash ^ (u32)value) * 0x100000001b3;
        return hash ^ (hash >> 32);
    }
};

static std::unordered_map<std::string, ConvexList> spriteMeshes;
static std::unordered_map<FrameKey, const ConvexList*> spriteMeshesPerFrame;

static asp::fs::Path lastLoadedFilePath = "";

static std::optional<ConvexList> parseConvexList(const matjson::Value& array);

static void parseFile(const asp::fs::Path& path) {
    spriteMeshes.clear();

    auto source = readResourceFile(path);
    if (!source.has_value())
        return;

    auto result = matjson::parse(source.value());
    if (!result.isOk())
        return;

    auto value = result.unwrap();
    if (!value.isObject())
        return;

    for (const auto& [name, polygons] : value) {
        auto convexList = parseConvexList(polygons);
        if (convexList.has_value())
            spriteMeshes[name] = convexList.value();
    }
}

void SpriteMeshDictionary::loadFromFile(const asp::fs::Path& path) {
    if (lastLoadedFilePath != path) {
        lastLoadedFilePath = path;
        parseFile(path);
    }

    spriteMeshesPerFrame.clear();

    auto cache = CCSpriteFrameCache::get();
    for (const auto& [name, mesh] : spriteMeshes) {
        auto frame = cache->spriteFrameByName(name.c_str());
        if (frame)
            spriteMeshesPerFrame[FrameKey(frame->getTexture(), frame->getRect(), frame->isRotated())] = &mesh;
    }
}

const ConvexList* SpriteMeshDictionary::getSpriteMeshForSprite(CCSprite* sprite) {
    auto it = spriteMeshesPerFrame.find(
        FrameKey(sprite->getTexture(), sprite->getTextureRect(), sprite->isTextureRectRotated())
    );
    return it != spriteMeshesPerFrame.end() ? it->second : nullptr;
}

static std::optional<ConvexPolygon> parseConvexPolygon(const matjson::Value& array);

static std::optional<ConvexList> parseConvexList(const matjson::Value& array) {
    if (!array.isArray()) return std::nullopt;

    ConvexList list;

    for (auto& value : array.as<std::vector<matjson::Value>>().unwrap()) {
        std::optional<ConvexPolygon> polygon = parseConvexPolygon(value);
        if (!polygon.has_value())
            return std::nullopt;

        list.addPolygon(polygon.value());
    }

    return list;
}

// It is assumed that the convex polygons are counter clockwise
static std::optional<ConvexPolygon> parseConvexPolygon(const matjson::Value& array) {
    if (!array.isArray())
        return std::nullopt;

    std::vector<glm::vec2> points;
    auto pointsJson = array.as<std::vector<matjson::Value>>().unwrap();

    for (auto& pointJson : pointsJson) {
        if (!pointJson.isArray())
            return std::nullopt;

        auto pointJsonArray = pointJson.as<std::vector<matjson::Value>>().unwrap();

        if (pointJsonArray.size() != 2)
            return std::nullopt;

        auto xValue = pointJsonArray[0];
        auto yValue = pointJsonArray[1];

        if (!xValue.isNumber() || !yValue.isNumber())
            return std::nullopt;

        points.push_back(glm::vec2 {
            xValue.as<float>().unwrap(),
            yValue.as<float>().unwrap()
        });
    }

    ConvexPolygon polygon;

    for (isize i = 0; i < points.size(); i++) {
        isize nextI = i + 1;
        if (nextI >= points.size()) nextI = 0;

        glm::vec2 p1 = points[i];
        glm::vec2 p2 = points[nextI];

        auto line = Line { p1, getClockwise(p2 - p1) };
        polygon.addLine(line);
    }

    return polygon;
}