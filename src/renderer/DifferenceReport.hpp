#pragma once

#include <common.hpp>
#include <array>
#include <filesystem>
#include <fstream>
#include <set>
#include <unordered_map>
#include "SpriteStore.hpp"

class Renderer;

/*
    Writes down everything that doesn't look the same as in the game while
    difference mode is on. Images only show where something is wrong, so this
    also goes through the sprites to find out which objects are to blame.
*/
class DifferenceReport {
public:
    explicit DifferenceReport(Renderer& renderer);
    ~DifferenceReport();

    // Whether enough time has passed since the last one
    bool isDue();

    /*
        All of the images have four bytes per pixel, starting from the bottom left.
        The game has drawn the first two of them, they are not always the same.
    */
    void add(
        const std::vector<u8>& firstVanilla,
        const std::vector<u8>& vanilla,
        const std::vector<u8>& bismuth,
        u32 width,
        u32 height
    );

private:
    enum class Kind {
        MISSING,
        EXTRA,
        MOVED,
        COLOR,
        LAYER,
        ORDER,
        COUNT
    };

    // In the order of the corners of a quad in cocos2d
    using Corners = std::array<glm::vec2, 4>;

    struct Quad {
        Corners corners;
        ::RGBA color;
        u8 node;
        u32 order;
    };

    struct GameSprite {
        cocos2d::CCSprite* sprite;
        Quad quad;
        bool isMatched = false;
    };

    void addGameSprites(cocos2d::CCSprite* sprite, u8 node);

    void compareSprites();
    void compareQuads(GameObject* object, cocos2d::CCSprite* sprite, const Quad& expected, const Quad& actual);
    void compareOrder(std::vector<std::pair<const Quad*, const Quad*>>& quads);

    bool isVisible(const Quad& quad) const;

    void addLine(Kind kind, GameObject* object, const Quad* expected, const Quad* actual);

    void saveImages(const std::vector<u8>& vanilla, const std::vector<u8>& bismuth, u32 width, u32 height);

private:
    using Clock = std::chrono::steady_clock;

    Renderer& renderer;
    std::filesystem::path directory;
    std::ofstream file;
    std::string place;

    Clock::time_point lastTime;
    Clock::time_point lastImageTime;
    float lastImageShare = 0.0f;
    u32 imageCount = 0;
    u32 skippedFrames = 0;

    std::vector<GameSprite> gameSprites;
    std::unordered_map<cocos2d::CCSprite*, u32> gameSpriteIndices;

    std::array<u32, (usize)Kind::COUNT> counts;
    // Every object only gets written down once
    std::set<std::pair<Kind, i32>> knownObjects;
};
