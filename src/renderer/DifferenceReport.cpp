#include "DifferenceReport.hpp"
#include "Renderer.hpp"

using namespace geode::prelude;

#define REPORT_INTERVAL std::chrono::milliseconds(100)

// How far apart these can be without anyone noticing
#define POSITION_TOLERANCE 0.02f
#define COLOR_TOLERANCE    0
#define PIXEL_TOLERANCE    8

#define IMAGE_INTERVAL  std::chrono::milliseconds(1500)
#define MIN_IMAGE_SHARE 0.0002f
#define MAX_IMAGE_COUNT 60

// Size of the places that are compared to find the worst one
#define BLOCK_SIZE 16

// Saving an image makes the game lag, which is something it doesn't always look right after
#define SKIPPED_FRAMES 3

static constexpr const char* KIND_NAMES[] = { "missing", "extra", "moved", "color", "layer", "order" };

DifferenceReport::DifferenceReport(Renderer& renderer) : renderer(renderer) {
    auto time = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
    auto name = fmt::format("{}", time.time_since_epoch().count());
    directory = std::filesystem::path(Mod::get()->getSaveDir().string()) / "difference" / name;

    std::error_code error;
    std::filesystem::create_directories(directory, error);
    file.open(directory / "report.txt");
    if (!file) {
        log::error("Couldn't create a report in {}", directory.string());
        return;
    }

    auto level = renderer.getPlayLayer()->m_level;
    file << fmt::format("{} by {} ({})\n", level->m_levelName, level->m_creatorName, level->m_levelID.value());
    file << "Bismuth " << Mod::get()->getVersion().toVString() << "\n";

    for (auto object : CCArrayExt<GameObject*, false>(renderer.getPlayLayer()->m_objects)) {
        if (renderer.getLiveSprites().isIgnored(object))
            continue;
        for (CCSprite* sprite : { (CCSprite*)object, object->m_colorSprite, object->m_glowSprite })
            liveObjects[sprite] = object;
    }
}

DifferenceReport::~DifferenceReport() {
    if (file)
        log::info("Differences have been written to {}", directory.string());
}

bool DifferenceReport::isDue() {
    if (skippedFrames > 0) {
        skippedFrames--;
        return false;
    }

    auto now = Clock::now();
    if (!file || now - lastTime < REPORT_INTERVAL)
        return false;

    lastTime = now;
    return true;
}

struct ImageDifference {
    u64 total = 0;
    u32 pixels = 0;
};

static ImageDifference compareImages(const std::vector<u8>& a, const std::vector<u8>& b) {
    ImageDifference ret;

    for (usize i = 0; i < a.size(); i += 4) {
        i32 difference = 0;
        for (usize c = 0; c < 3; c++)
            difference = std::max(difference, std::abs(a[i + c] - b[i + c]));
        ret.total  += difference;
        ret.pixels += difference > PIXEL_TOLERANCE;
    }

    return ret;
}

void DifferenceReport::add(
    const std::vector<u8>& firstVanilla,
    const std::vector<u8>& vanilla,
    const std::vector<u8>& bismuth,
    u32 width,
    u32 height
) {
    auto layer = renderer.getPlayLayer();
    place = fmt::format(
        "{:.3f}\t{:.2f}\t{:.1f}",
        layer->m_gameState.m_levelTime,
        layer->getCurrentPercent(),
        layer->m_player1->getPositionX()
    );

    compareSprites();

    auto difference = compareImages(vanilla, bismuth);
    auto expected   = compareImages(vanilla, firstVanilla);

    float pixels = (float)width * height;
    float share  = difference.pixels / pixels;

    file << fmt::format("{}\tframe\t{:.4f}%\t{:.4f}", place, share * 100.0f, difference.total / pixels);
    for (usize i = 0; i < counts.size(); i++)
        file << '\t' << KIND_NAMES[i] << ' ' << counts[i];

    const auto& state = layer->m_gameState;
    file << fmt::format("\tcamera {:.2f},{:.2f} zoom {:.3f}", state.m_cameraPosition.x, state.m_cameraPosition.y, state.m_cameraZoom);
    // How different the game is from itself
    file << fmt::format("\tgame {:.4f}%\n", expected.pixels / pixels * 100.0f);

    bool isWorse = share > lastImageShare * 3.0f;
    if (
        share >= MIN_IMAGE_SHARE &&
        imageCount < MAX_IMAGE_COUNT &&
        (isWorse || Clock::now() - lastImageTime >= IMAGE_INTERVAL)
    ) {
        lastImageTime  = Clock::now();
        lastImageShare = share;
        skippedFrames  = SKIPPED_FRAMES;
        saveImages(vanilla, bismuth, width, height);
        writeWorstPlace(vanilla, bismuth, width, height);
    }

    // The game could crash before the end of the level
    file.flush();
}

//// SPRITES ////

static bool isCloseTo(const glm::vec2& a, const glm::vec2& b) {
    return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec2(POSITION_TOLERANCE)));
}

static glm::vec2 toGLM(const ccVertex3F& vertex) {
    return { vertex.x, vertex.y };
}

void DifferenceReport::addGameSprites(CCSprite* sprite, u8 node) {
    if (!sprite->isVisible())
        return;

    auto children = sprite->getChildren();
    u32 count = children ? children->count() : 0;
    u32 index = 0;

    for (; index < count; index++) {
        auto child = static_cast<CCSprite*>(children->objectAtIndex(index));
        if (child->getZOrder() >= 0)
            break;
        addGameSprites(child, node);
    }

    if (!sprite->getDontDraw() && renderer.getSpriteStore().getSource(sprite)) {
        auto quad  = sprite->getQuad();
        auto color = quad.bl.colors;

        gameSpriteIndices[sprite] = gameSprites.size();
        gameSprites.push_back({
            sprite,
            {
                { toGLM(quad.tl.vertices), toGLM(quad.bl.vertices), toGLM(quad.tr.vertices), toGLM(quad.br.vertices) },
                { color.r, color.g, color.b, color.a },
                node,
                (u32)gameSprites.size()
            }
        });
    }

    for (; index < count; index++)
        addGameSprites(static_cast<CCSprite*>(children->objectAtIndex(index)), node);
}

void DifferenceReport::addLiveSprites(CCSprite* sprite, u8 node) {
    std::vector<ccV3F_C4B_T2F_Quad> quads;
    LiveSprites::appendQuads(sprite, quads);
    liveRanges[sprite] = { (u32)gameSprites.size(), (u32)quads.size() };

    for (const auto& quad : quads) {
        auto color = quad.bl.colors;
        gameSprites.push_back({
            sprite,
            {
                { toGLM(quad.tl.vertices), toGLM(quad.bl.vertices), toGLM(quad.tr.vertices), toGLM(quad.br.vertices) },
                { color.r, color.g, color.b, color.a },
                node,
                (u32)gameSprites.size()
            }
        });
    }
}

GameObject* DifferenceReport::getObject(CCSprite* sprite) const {
    if (auto source = renderer.getSpriteStore().getSource(sprite))
        return source->object;

    auto it = liveObjects.find(sprite);
    return it != liveObjects.end() ? it->second : nullptr;
}

bool DifferenceReport::isVisible(const Quad& quad) const {
    const auto& nodes = renderer.getNodeTable().getNodes();
    auto color = quad.color;

    bool isEmpty = color.r == 0 && color.g == 0 && color.b == 0;
    bool isAdded = nodes[quad.node]->getBlendFunc().dst == GL_ONE && !renderer.isOpacityUsed();
    if (isEmpty && (color.a == 0 || isAdded))
        return false;

    const auto& area = renderer.getVisibleArea();
    auto low  = glm::vec2(INFINITY);
    auto high = glm::vec2(-INFINITY);

    for (const auto& corner : quad.corners) {
        auto offset   = corner - area.getPosition();
        auto distance = glm::vec2(glm::dot(area.getRight(), offset), glm::dot(area.getUp(), offset));
        low  = glm::min(low,  distance);
        high = glm::max(high, distance);
    }

    // The area is slightly bigger than the screen
    return glm::all(glm::greaterThan(high, glm::vec2(1.0f))) &&
           glm::all(glm::lessThan(low, area.getSize() - 1.0f)) &&
           high != low;
}

static i32 getColorDistance(const ::RGBA& a, const ::RGBA& b) {
    return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b) + std::abs(a.a - b.a);
}

// The corners can be in any order
static bool hasSameCorners(const std::array<glm::vec2, 4>& a, const std::array<glm::vec2, 4>& b) {
    return std::ranges::all_of(a, [&](const glm::vec2& corner) {
        return std::ranges::any_of(b, [&](const glm::vec2& other) { return isCloseTo(corner, other); });
    });
}

void DifferenceReport::compareSprites() {
    counts.fill(0);
    gameSprites.clear();
    gameSpriteIndices.clear();
    liveRanges.clear();

    const auto& liveSprites = renderer.getLiveSprites();
    const auto& nodes = renderer.getNodeTable().getNodes();
    for (usize i = 0; i < nodes.size(); i++) {
        for (auto sprite : CCArrayExt<CCSprite*, false>(nodes[i]->getChildren()))
            liveSprites.isIgnored(sprite) ? addGameSprites(sprite, i) : addLiveSprites(sprite, i);
    }

    auto drawnSprites = renderer.getSpriteStore().readDrawnSprites();

    std::vector<Quad> quads;
    quads.reserve(drawnSprites.size());

    std::vector<u32> animatedQuads;
    std::vector<std::pair<const Quad*, const Quad*>> pairs;

    for (const auto& drawn : drawnSprites) {
        if (drawn.liveQuad) {
            auto it = liveRanges.find(liveSprites.getOwner(*drawn.liveQuad));
            if (it == liveRanges.end() || it->second.drawnCount == it->second.count)
                continue;

            // They come straight from the game, so only the place they are drawn in can be wrong
            auto& expected = gameSprites[it->second.start + it->second.drawnCount++];
            expected.isMatched = true;
            quads.push_back(expected.quad);
            quads.back().node  = drawn.node;
            quads.back().order = quads.size() - 1;
            pairs.push_back({ &expected.quad, &quads.back() });
            continue;
        }

        glm::mat2 transform = drawn.visible.transform;
        glm::vec2 position  = drawn.visible.position;
        glm::vec2 right     = drawn.sprite.right;
        glm::vec2 up        = drawn.sprite.up;

        // Sprites that are flipped are stored the other way around
        bool isFlipX = drawn.source.sprite && drawn.source.sprite->isFlipX();
        bool isFlipY = drawn.source.sprite && drawn.source.sprite->isFlipY();

        auto getCorner = [&](bool isRight, bool isUp) {
            glm::vec2 corner = drawn.sprite.origin;
            if (isRight != isFlipX) corner += right;
            if (isUp    != isFlipY) corner += up;
            return transform * corner + position;
        };

        quads.push_back({
            { getCorner(false, true), getCorner(false, false), getCorner(true, true), getCorner(true, false) },
            std::bit_cast<::RGBA>(drawn.visible.color),
            drawn.node,
            (u32)quads.size()
        });

        auto sprite = drawn.source.sprite;
        if (!sprite) {
            // The images of animated objects are shared
            animatedQuads.push_back(quads.size() - 1);
            continue;
        }

        auto it = gameSpriteIndices.find(sprite);
        if (it == gameSpriteIndices.end()) {
            if (isVisible(quads.back()))
                addLine(Kind::EXTRA, drawn.source.object, nullptr, &quads.back());
            continue;
        }

        auto& expected = gameSprites[it->second];
        expected.isMatched = true;
        compareQuads(drawn.source.object, sprite, expected.quad, quads.back());
        pairs.push_back({ &expected.quad, &quads.back() });
    }

    for (const auto& expected : gameSprites) {
        if (expected.isMatched || !isVisible(expected.quad))
            continue;

        auto source = renderer.getSpriteStore().getSource(expected.sprite);

        if (source && source->isAnimated) {
            // The other corners depend on whether the image is flipped
            auto center = (expected.quad.corners[1] + expected.quad.corners[2]) * 0.5f;
            auto it = animatedQuads.end();
            i32 closest = INT_MAX;

            // The base and the detail of an object are in the same place
            for (auto other = animatedQuads.begin(); other != animatedQuads.end(); other++) {
                const auto& corners = quads[*other].corners;
                if (quads[*other].node != expected.quad.node || !isCloseTo((corners[1] + corners[2]) * 0.5f, center))
                    continue;

                i32 distance = getColorDistance(quads[*other].color, expected.quad.color);
                if (distance < closest) {
                    closest = distance;
                    it = other;
                }
            }

            if (it != animatedQuads.end()) {
                auto actual = quads[*it];
                // Another image usually has another size
                if (hasSameCorners(actual.corners, expected.quad.corners))
                    actual.corners = expected.quad.corners;
                compareQuads(source->object, expected.sprite, expected.quad, actual);
                animatedQuads.erase(it);
                continue;
            }
        }

        addLine(Kind::MISSING, getObject(expected.sprite), &expected.quad, nullptr);
    }

    for (u32 index : animatedQuads) {
        if (isVisible(quads[index]))
            addLine(Kind::EXTRA, nullptr, nullptr, &quads[index]);
    }

    compareOrder(pairs);
    drawnQuads = std::move(quads);
}

void DifferenceReport::compareQuads(GameObject* object, CCSprite* sprite, const Quad& expected, const Quad& actual) {
    if (!isVisible(expected) && !isVisible(actual))
        return;

    if (expected.node != actual.node)
        addLine(Kind::LAYER, object, &expected, &actual);

    for (usize i = 0; i < 4; i++) {
        // The upper corners of these have been moved down
        if (sprite->getUseVertexMod() && (i == 0 || i == 2))
            continue;

        if (!isCloseTo(expected.corners[i], actual.corners[i])) {
            addLine(Kind::MOVED, object, &expected, &actual);
            break;
        }
    }

    auto isDifferent = [](u8 a, u8 b) { return std::abs(a - b) > COLOR_TOLERANCE; };
    if (
        isDifferent(expected.color.r, actual.color.r) ||
        isDifferent(expected.color.g, actual.color.g) ||
        isDifferent(expected.color.b, actual.color.b) ||
        isDifferent(expected.color.a, actual.color.a)
    ) {
        addLine(Kind::COLOR, object, &expected, &actual);
    }
}

static bool isTouching(const std::array<glm::vec2, 4>& a, const std::array<glm::vec2, 4>& b) {
    auto getLow  = [](const auto& c) { return glm::min(glm::min(c[0], c[1]), glm::min(c[2], c[3])); };
    auto getHigh = [](const auto& c) { return glm::max(glm::max(c[0], c[1]), glm::max(c[2], c[3])); };

    return glm::all(glm::lessThan(getLow(a), getHigh(b))) &&
           glm::all(glm::lessThan(getLow(b), getHigh(a)));
}

void DifferenceReport::compareOrder(std::vector<std::pair<const Quad*, const Quad*>>& quads) {
    const auto& nodes = renderer.getNodeTable().getNodes();

    for (usize i = 0; i < quads.size(); i++) {
        const auto& [expected, actual] = quads[i];
        // It makes no difference when everything is added together
        if (nodes[actual->node]->getBlendFunc().dst == GL_ONE || !isVisible(*expected))
            continue;

        // The sprites of a node all come after each other
        for (usize j = i; j-- > 0 && quads[j].second->node == actual->node;) {
            const auto& [otherExpected, otherActual] = quads[j];

            if (
                otherExpected->order > expected->order &&
                otherExpected->node == expected->node &&
                isTouching(otherExpected->corners, expected->corners) &&
                isVisible(*otherExpected)
            ) {
                addLine(Kind::ORDER, getObject(gameSprites[expected->order].sprite), expected, otherExpected);
                break;
            }
        }
    }
}

static bool isInside(const std::array<glm::vec2, 4>& corners, const glm::vec2& point) {
    bool hasLeft = false, hasRight = false;

    for (auto [from, to] : { std::pair(0, 1), std::pair(1, 3), std::pair(3, 2), std::pair(2, 0) }) {
        auto edge   = corners[to] - corners[from];
        auto offset = point - corners[from];
        float side  = edge.x * offset.y - edge.y * offset.x;
        hasLeft  |= side > 0.0f;
        hasRight |= side < 0.0f;
    }

    return !hasLeft || !hasRight;
}

void DifferenceReport::writeWorstPlace(
    const std::vector<u8>& vanilla,
    const std::vector<u8>& bismuth,
    u32 width,
    u32 height
) {
    u32 worst = 0;
    glm::uvec2 worstBlock = { 0, 0 };

    for (u32 y = 0; y + BLOCK_SIZE <= height; y += BLOCK_SIZE) {
        for (u32 x = 0; x + BLOCK_SIZE <= width; x += BLOCK_SIZE) {
            u32 total = 0;
            for (u32 i = 0; i < BLOCK_SIZE * BLOCK_SIZE; i++) {
                usize pixel = ((usize)(y + i / BLOCK_SIZE) * width + x + i % BLOCK_SIZE) * 4;
                for (usize c = 0; c < 3; c++)
                    total += std::abs(vanilla[pixel + c] - bismuth[pixel + c]);
            }

            if (total > worst) {
                worst = total;
                worstBlock = { x, y };
            }
        }
    }

    const auto& area = renderer.getVisibleArea();
    auto share = (glm::vec2(worstBlock) + BLOCK_SIZE * 0.5f) / glm::vec2(width, height);
    auto point = area.getPosition() + area.getRight() * (area.getSize().x * share.x) + area.getUp() * (area.getSize().y * share.y);

    auto write = [&](const char* name, const Quad& quad, CCSprite* sprite) {
        if (!isInside(quad.corners, point) || !isVisible(quad))
            return;

        auto object = sprite ? getObject(sprite) : nullptr;
        file << fmt::format(
            "\t{}\t{}\tnode {}\tcolor {},{},{},{}\tobject {} {}\n",
            name, quad.order, quad.node, quad.color.r, quad.color.g, quad.color.b, quad.color.a,
            object ? object->m_objectID : 0, object ? object->m_uniqueID : 0
        );
    };

    file << fmt::format("{}\tplace\t{:.1f},{:.1f}\tpixel {},{}\n", place, point.x, point.y, worstBlock.x, height - worstBlock.y);
    for (const auto& sprite : gameSprites)
        write("game", sprite.quad, sprite.sprite);
    for (const auto& quad : drawnQuads)
        write("mod", quad, nullptr);
}

//// WRITING ////

void DifferenceReport::addLine(Kind kind, GameObject* object, const Quad* expected, const Quad* actual) {
    counts[(usize)kind]++;

    if (!knownObjects.insert({ kind, object ? object->m_uniqueID : 0 }).second)
        return;

    file << place << '\t' << KIND_NAMES[(usize)kind];

    if (object) {
        file << fmt::format(
            "\t{}\t{}\t{:.2f} {:.2f}\t{:.2f} {:.2f}\t",
            object->m_objectID, object->m_uniqueID,
            object->m_startPosition.x, object->m_startPosition.y,
            object->m_positionX, object->m_positionY
        );

        for (i32 i = 0; object->m_groups && i < object->m_groupCount; i++)
            file << (i ? "," : "") << (*object->m_groups)[i];
    } else
        file << "\t0\t0\t\t\t";

    for (auto quad : { expected, actual }) {
        if (!quad) {
            file << "\t-";
            continue;
        }

        file << fmt::format("\tnode {}", quad->node);
        for (const auto& corner : quad->corners)
            file << fmt::format(" {:.3f},{:.3f}", corner.x, corner.y);
        file << fmt::format(" color {},{},{},{}", quad->color.r, quad->color.g, quad->color.b, quad->color.a);
    }

    if (kind == Kind::ORDER) {
        file << fmt::format(
            "\tarrival {} {}",
            gameSprites[expected->order].sprite->getOrderOfArrival(),
            gameSprites[actual->order].sprite->getOrderOfArrival()
        );
    }

    // Tells apart what the game has set from what it should be right now
    if (kind == Kind::COLOR && object) {
        auto layer = renderer.getPlayLayer();
        auto begin = layer->m_activeObjects.begin();
        auto end   = begin + layer->m_activeObjectsCount;

        file << fmt::format(
            "\tactive {} opacity {} groups {:.3f} channel {:.3f} type {} skipped {}",
            std::find(begin, end, object) != end ? 1 : 0,
            object->getOpacity(),
            object->groupOpacityMod(),
            object->m_baseColor ? object->m_baseColor->m_opacity : -1.0f,
            object->m_colorType,
            object->m_unk3F8 ? 1 : 0
        );
    }

    file << '\n';
}

// Puts both of the images next to each other at half their size
void DifferenceReport::saveImages(
    const std::vector<u8>& vanilla,
    const std::vector<u8>& bismuth,
    u32 width,
    u32 height
) {
    u32 halfWidth  = width / 2;
    u32 halfHeight = height / 2;
    std::vector<u8> pixels((usize)halfWidth * 2 * halfHeight * 4);

    for (u32 y = 0; y < halfHeight; y++) {
        u32 sourceY = (halfHeight - 1 - y) * 2;

        for (u32 x = 0; x < halfWidth * 2; x++) {
            const auto& source = x < halfWidth ? vanilla : bismuth;
            usize start = ((usize)sourceY * width + (x % halfWidth) * 2) * 4;
            u8* pixel   = &pixels[((usize)y * halfWidth * 2 + x) * 4];

            for (usize c = 0; c < 3; c++) {
                pixel[c] = (
                    source[start + c] + source[start + 4 + c] +
                    source[start + width * 4 + c] + source[start + width * 4 + 4 + c] + 2
                ) / 4;
            }
            pixel[3] = 255;
        }
    }

    auto image = new CCImage();
    if (image->initWithImageData(pixels.data(), pixels.size(), CCImage::kFmtRawData, halfWidth * 2, halfHeight, 8)) {
        auto name = fmt::format("{:03}.png", imageCount++);
        image->saveToFile((directory / name).string().c_str(), true);
        file << place << "\timage\t" << name << '\n';
    }
    image->release();
}
