#include "Renderer.hpp"
#include "ObjectPrefetcher.hpp"
#include "LevelReducer.hpp"
#include "../HotKey.hpp"
#include "../profiler.hpp"

using namespace geode::prelude;

// Number of storage buffers used by the shaders
#define CULLING_STORAGE_BUFFER_COUNT 16
#define DRAWING_STORAGE_BUFFER_COUNT 6

// Used by the game when objects don't pulse
#define NEUTRAL_AUDIO_SCALE 0.5f

// Objects that scale out get this much bigger
#define ENTER_SCALE_OUT_ID   4
#define ENTER_SCALE_OUT_SIZE 1.75f

// Enter effects between these come from a certain direction
#define FIRST_MOVING_ENTER_ID 5
#define LAST_MOVING_ENTER_ID  13

static bool isMovingEnterEffect(u32 effect) {
    return effect >= FIRST_MOVING_ENTER_ID && effect <= LAST_MOVING_ENTER_ID;
}

static Renderer* currentRenderer = nullptr;

//// BATCH NODES ////

RendererBatchNode* RendererBatchNode::create(Renderer* renderer, CCSpriteBatchNode* original, u8 index) {
    auto ret = new RendererBatchNode;
    ret->renderer = renderer;
    ret->original = original;
    ret->index    = index;
    ret->autorelease();
    return ret;
}

void RendererBatchNode::draw() {
    if (renderer)
        renderer->drawBatchNode(original, index);
}

//// INITIALIZATION ////

Renderer::Renderer(PlayLayer* layer)
    : layer(layer),
      nodeTable(layer),
      spriteStore(layer, nodeTable, groupManager, liveSprites),
      triggerTracker(layer, groupManager),
      areaEffects(layer, groupManager),
      differenceMode(*this) {}

Renderer::~Renderer() {
    for (auto& node : batchNodes)
        node->removeRenderer();

    if (vertexArray)
        glDeleteVertexArrays(1, &vertexArray);

    if (currentRenderer == this)
        currentRenderer = nullptr;
}

Renderer* Renderer::get() {
    return currentRenderer;
}

Renderer* Renderer::get(CCNode* layer) {
    return currentRenderer && currentRenderer->layer == layer ? currentRenderer : nullptr;
}

static void showFailureNotification() {
    auto notification = Notification::create(
        "Failed to initialize Bismuth. Proceeding with Vanilla.",
        NotificationIcon::Error,
        5.0f
    );

    notification->retain();

    CCDirector::get()->getActionManager()->addAction(
        CCSequence::create(
            CCDelayTime::create(0.1f),
            CCCallFunc::create(notification, callfunc_selector(Notification::show)),
            CCCallFunc::create(notification, callfunc_selector(Notification::release)),
            nullptr
        ),
        notification,
        false
    );
}

Renderer* Renderer::create(PlayLayer* layer) {
    // The previous level could still be around, it keeps its own renderer until it's gone
    if (get(layer) || !Mod::get()->getSettingValue<bool>("enabled"))
        return nullptr;

    if (!isOpenGLAtLeastVersion(4, 3)) {
        log::error("Device doesn't support OpenGL 4.3. OpenGL version: {}", (const char*)glGetString(GL_VERSION));
        showFailureNotification();
        return nullptr;
    }

    if (!hasLoadedNewerOpenGLFunctions())
        loadNewerOpenGLFunctions();

    auto ret = new Renderer(layer);
    if (ret->init()) {
        ret->autorelease();
        currentRenderer = ret;
        return ret;
    }

    log::error("Failed to initialize renderer");
    delete ret;
    showFailureNotification();
    return nullptr;
}

bool Renderer::checkOpenGLSupport() {
    i32 bindings = 0, cullingBuffers = 0, drawingBuffers = 0;
    glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &bindings);
    glGetIntegerv(GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS, &cullingBuffers);
    glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &drawingBuffers);

    log::info("OpenGL {} on {}", (const char*)glGetString(GL_VERSION), (const char*)glGetString(GL_RENDERER));
    log::info("Storage buffers: {} bindings, {} compute, {} vertex", bindings, cullingBuffers, drawingBuffers);

    if (
        bindings <= AREA_CURVE_BUFFER_BINDING ||
        cullingBuffers < CULLING_STORAGE_BUFFER_COUNT ||
        drawingBuffers < DRAWING_STORAGE_BUFFER_COUNT
    ) {
        log::error("Device doesn't support enough storage buffers");
        return false;
    }

    return true;
}

bool Renderer::init() {
    if (!CCNode::init() || !checkOpenGLSupport())
        return false;

    LoadingTimes times;

    debugToolsEnabled  = Mod::get()->getSettingValue<bool>("debug_tools");
    disableObjectPulse = Mod::get()->getSettingValue<bool>("disable_object_pulse");

    // Without shaders, the level should be left the way it is
    if (!shaders.load())
        return false;

    auto& drawingShader = shaders.getDrawing();
    mvpLocation             = drawingShader.location("u_mvp");
    directQuadStartLocation = drawingShader.location("u_directQuadStart");
    drawingShader.setInt("u_spriteSheetTexture", 0);

    times.add("shaders");
    if (debugToolsEnabled)
        spriteStore.keepSources();
    addObjects(times);

    if (!spriteStore.isValid()) {
        log::error("Level has too many sprites");
        return false;
    }

    times.add("cleanup");
    spriteStore.createBuffers();
    colorChannelBuffer = Buffer::createDynamicDraw("ColorChannelBuffer", sizeof(ColorChannelBuffer));
    gameStateBuffer    = Buffer::createDynamicDraw("GameStateBuffer", sizeof(GameStateBuffer));

    glGenVertexArrays(1, &vertexArray);

    createBatchNodes();

    debugText = DebugText::create();
    debugText->setVisible(false);
    addChild(debugText);

    setID("renderer"_spr);
    setEnabled(true);

    times.add("buffers");

    log::info(
        "Renderer initialized in {} ms: {} objects drawn by the GPU ({} sprites, {} group combinations), {} by the game",
        times.getTotal(),
        spriteStore.getObjectCount(),
        spriteStore.getSpriteCount(),
        groupManager.getGroupCombinationCount(),
        spriteStore.getLiveObjectCount()
    );
    log::debug("Loading times: {}", times.getText());
    return true;
}

// The game adds these right after the portal they belong to
#define PORTAL_BACK_ID 38
#define TELEPORT_EXIT_ID 749

#define PORTAL_COLOR_MAX_OBJECTS 5000

void Renderer::addObjects(LoadingTimes& times) {
    ObjectClassifier classifier(layer, nodeTable);
    times.add("triggers");
    const auto& areaTargets = classifier.getAreaTargets();

    std::bitset<COLOR_CHANNEL_COUNT> channels;
    std::vector<GameObject*> objectsToRemove;

    findPortalColors();
    spriteStore.reserve(layer->m_objects->count());

    GameObject* lastPortal = nullptr;
    ObjectPrefetcher prefetcher(layer->m_objects);

    for (auto object : CCArrayExt<GameObject*, false>(layer->m_objects)) {
        prefetcher.advance();

        bool isDrawable  = classifier.isDrawable(object);
        bool isSupported = classifier.isSupported(object);

        // The parts of a portal always have the same color as the portal itself
        GameObject* colorOwner = nullptr;
        if (object->m_objectID != PORTAL_BACK_ID && object->m_objectID != TELEPORT_EXIT_ID)
            lastPortal = object;
        else if (lastPortal && object->m_mainColorKeyIndex > 0 && object->m_mainColorKeyIndex == lastPortal->m_mainColorKeyIndex)
            colorOwner = lastPortal;

        if (isDrawable) {
            for (int channel : { object->m_activeMainColorID, object->m_activeDetailColorID }) {
                if (channel > 0 && channel < COLOR_CHANNEL_COUNT)
                    channels.set(channel);
            }

            if (isSupported) {
                auto entry = areaTargets.getEntry(object);
                // The game uses this to tell apart objects that only have to be moved once per frame
                bool isStatic = !object->m_isDecoration2;

                auto portalColor = object->m_mainColorKeyIndex > 0
                    ? portalColors.find(object->m_mainColorKeyIndex)
                    : portalColors.end();

                spriteStore.addObject(
                    object,
                    groupManager.addObject(object, isStatic, entry ? entry->areaClass : 0),
                    areaEffects.addObject(object, areaTargets),
                    colorOwner,
                    portalColor != portalColors.end() ? portalColor->second : 0
                );
            } else
                spriteStore.addLiveObject(object);
        }

        if (!isSupported || object->m_isUIObject)
            continue;

        if (debugToolsEnabled) {
            liveSprites.ignoreSprite(object);
            if (object->m_colorSprite) liveSprites.ignoreSprite(object->m_colorSprite);
            if (object->m_glowSprite)  liveSprites.ignoreSprite(object->m_glowSprite);

            // The game draws them too, so everything random has to be the same
            areaEffects.trackObject(object);
        } else {
            gpuObjects.insert(object);
            objectsToRemove.push_back(object);

            if (areaTargets.isAffected(object) && classifier.isPositionUsed(object))
                areaEffects.trackObject(object);
        }
    }

    times.add("objects");

    if (areaEffects.hasClusters()) {
        spriteStore.forEachInstance([&](GameObject* object, u32 instance) {
            areaEffects.setInstance(object, instance);
        });
    }

    groupManager.finish();
    areaEffects.finish(areaTargets);

    for (i32 i = 0; i < COLOR_CHANNEL_COUNT; i++) {
        if (channels[i])
            usedChannels.push_back(i);
    }

    // The colors the level starts with
    blendingChannels = getBlendingChannels(
        layer->m_levelSettings && layer->m_levelSettings->m_effectManager
            ? layer->m_levelSettings->m_effectManager
            : layer->m_effectManager
    );
    findVariableChannels();

    spriteStore.findArrivals(blendingChannels, variableChannels);
    spriteStore.sortSprites(blendingChannels, variableChannels);

    if (!spriteStore.isValid())
        return;

    times.add("sorting");

    LevelReducer reducer(layer, classifier);

    for (auto object : objectsToRemove) {
        object->deactivateObject(true);

        // The game still has to find these, that's how it decides what color they have
        if (!portalColors.contains(object->m_mainColorKeyIndex))
            reducer.removeObject(object);
    }

    reducer.finish();
    reducedObjectCount = reducer.getRemovedCount();

    if (objectsToRemove.empty())
        return;

    remainingObjects = CCArray::create();
    for (auto object : CCArrayExt<GameObject*, false>(layer->m_objects)) {
        if (!reducer.isUntouched(object))
            remainingObjects->addObject(object);
    }
}

static bool hasOwnColor(GameObject* object) {
    return object->m_activeMainColorID > 0 || object->m_baseUsesHSV;
}

/*
    Objects with the same color key all get the color of the first one that is on the screen.
    The back of a portal has the key of its portal, but it's white. So everyone turns white
    once the portal has left the screen and the back hasn't.
*/
void Renderer::findPortalColors() {
    std::unordered_map<i32, u32> objectCounts;
    std::vector<i32> keys;

    GameObject* lastPortal = nullptr;

    for (auto object : CCArrayExt<GameObject*, false>(layer->m_objects)) {
        i32 key = object->m_mainColorKeyIndex;
        if (key <= 0)
            continue;

        objectCounts[key]++;

        if (object->m_objectID != PORTAL_BACK_ID) {
            if (object->m_objectID != TELEPORT_EXIT_ID)
                lastPortal = object;
            continue;
        }

        bool hasPortal = lastPortal && lastPortal->m_mainColorKeyIndex == key;
        if (hasPortal && hasOwnColor(lastPortal) && std::find(keys.begin(), keys.end(), key) == keys.end())
            keys.push_back(key);
    }

    for (auto key : keys) {
        // Keeping all of these around for the game is not worth it if there are too many
        if (objectCounts[key] <= PORTAL_COLOR_MAX_OBJECTS && portalColors.size() + 1 < PORTAL_COLOR_LIMIT)
            portalColors.emplace(key, portalColors.size() + 1);
    }
}

void Renderer::createBatchNodes() {
    const auto& nodes = nodeTable.getNodes();

    for (usize i = 0; i < nodes.size(); i++) {
        auto node = RendererBatchNode::create(this, nodes[i], i);
        node->setID(fmt::format("{}/batch-node-{}", Mod::get()->getID(), i));

        nodes[i]->getParent()->addChild(node, nodes[i]->getZOrder());
        // Nodes that have the same z order stay in the order they have been added in
        node->setOrderOfArrival(nodes[i]->getOrderOfArrival());

        batchNodes.push_back(node);
    }
}

//// BLENDING ////

// Triggers that always change the same color channel
static const std::unordered_map<i32, i32> colorTriggerChannels = {
    { 29,  COLOR_CHANNEL_BG },
    { 30,  COLOR_CHANNEL_G1 },
    { 104, COLOR_CHANNEL_LINE },
    { 105, COLOR_CHANNEL_OBJ },
    { 221, 1 },
    { 717, 2 },
    { 718, 3 },
    { 743, 4 },
    { 744, COLOR_CHANNEL_3DL }
};

static i32 getChannelOfColorTrigger(GameObject* object) {
    auto it = colorTriggerChannels.find(object->m_objectID);
    if (it != colorTriggerChannels.end())
        return it->second;

    if (object->m_objectID == 899 || object->m_objectID == 900 || object->m_objectID == 915)
        return static_cast<EffectGameObject*>(object)->m_targetColor;

    return 0;
}

// The game doesn't care about what the level says for these
static bool isAlwaysBlending(i32 channel) {
    return channel == COLOR_CHANNEL_P1 ||
           channel == COLOR_CHANNEL_P2 ||
           channel == COLOR_CHANNEL_LBG;
}

void Renderer::findVariableChannels() {
    for (auto object : CCArrayExt<GameObject*, false>(layer->m_objects)) {
        i32 channel = getChannelOfColorTrigger(object);
        if (channel <= 0 || channel >= COLOR_CHANNEL_COUNT || isAlwaysBlending(channel))
            continue;

        if (static_cast<EffectGameObject*>(object)->m_usesBlending != blendingChannels[channel])
            variableChannels.set(channel);
    }
}

ChannelSet Renderer::getBlendingChannels(GJEffectManager* effectManager) const {
    ChannelSet ret;
    const auto& actions = effectManager->m_colorActionVector;

    for (auto channel : usedChannels) {
        auto action = (usize)channel < actions.size() ? actions[channel] : nullptr;
        if (isAlwaysBlending(channel) || (action && action->m_blending))
            ret.set(channel);
    }

    return ret;
}

void Renderer::updateBlendingChannels() {
    auto current = getBlendingChannels(layer->m_effectManager);
    auto unexpected = (current ^ blendingChannels) & ~variableChannels;

    if (unexpected.any()) {
        log::info("{} color channels changed blending unexpectedly, sorting again", unexpected.count());

        variableChannels |= unexpected;
        spriteStore.sortSprites(current, variableChannels);
        spriteStore.createBuffers();
        blendingChannels = current;
    }

    for (auto& word : colorChannels.u_channelBlending)
        word = 0;

    for (auto channel : usedChannels) {
        if (current[channel])
            colorChannels.u_channelBlending[channel / 32] |= 1u << (channel % 32);
    }
}

//// UPDATING ////

void Renderer::update(float dt) {
    updateMirrorState();
    areaEffects.beginFrame();

    gameTimer += dt;
    isOutdated = true;
    isNewFrame = true;
}

void Renderer::reset() {
    groupManager.resetGroupStates();
    areaEffects.reset();
    mirrorState = 0;
    isOutdated  = true;

    hadMovingObjects  = false;
    hadGrowingObjects = false;

    // This makes all the enter effects start over
    frame  += 2;
    attempt = attempt % (ATTEMPT_LIMIT - 1) + 1;

    if (gameTimer == 0.0)
        return;

    const auto& state = layer->m_gameState;
    float screenRight = state.m_cameraPosition.x + CCDirector::get()->getWinSize().width / state.m_cameraZoom;

    if (spriteStore.finishAttempt(screenRight)) {
        spriteStore.sortSprites(blendingChannels, variableChannels);
        spriteStore.createBuffers();
    }
}

void Renderer::updateMirrorState() {
    const auto& state = layer->m_gameState;
    bool isLeaving    = layer->m_cameraFlip == -1.0f;
    u32 changes       = 0;

    // The changes stay until they have been drawn
    if (!isNewFrame)
        mirrorState = MIRROR_STATE_ATTEMPT(mirrorState);

    if (state.m_levelFlipProgress > 0.0f && state.m_levelFlipProgress < 1.0f) {
        float progress = isLeaving ? 1.0f - state.m_levelFlipProgress : state.m_levelFlipProgress;

        if (progress >= 0.5f)
            changes = MIRROR_STATE_IS_FLIPPED;
        else if (state.m_inSecondHalfOfFlipAnimation)
            changes = MIRROR_STATE_IS_RETURNING | (isLeaving ? MIRROR_STATE_IS_LEAVING : 0);
    } else if (layer->m_resetActiveObjects)
        changes = MIRROR_STATE_IS_FINISHED;

    if (changes == 0)
        return;

    // Whatever is left of the previous attempts doesn't count anymore
    if (mirrorState == 0) {
        mirrorAttempt = mirrorAttempt % (MIRROR_ATTEMPT_LIMIT - 1) + 1;
        mirrorState   = mirrorAttempt;
    }

    mirrorState = MIRROR_STATE_ATTEMPT(mirrorState) | changes;
}

void Renderer::updateWhitePortals() {
    if (portalColors.empty())
        return;

    u32 found = 0;
    whitePortals = 0;

    for (i32 i = 0; i < layer->m_activeObjectsCount; i++) {
        auto object = layer->m_activeObjects[i];

        auto it = portalColors.find(object->m_mainColorKeyIndex);
        if (it == portalColors.end() || ((found >> it->second) & 1) != 0)
            continue;

        found |= 1u << it->second;
        if (!hasOwnColor(object))
            whitePortals |= 1u << it->second;
    }
}

void Renderer::filterActiveObjects() {
    updateWhitePortals();

    if (debugToolsEnabled)
        return;

    auto& objects = layer->m_activeObjects;
    i32 count = 0;

    for (i32 i = 0; i < layer->m_activeObjectsCount; i++) {
        auto object = objects[i];
        if (!gpuObjects.contains(object))
            objects[count++] = object;
    }

    layer->m_activeObjectsCount = count;
}

void Renderer::stopObjectPulse() {
    if (!disableObjectPulse)
        return;

    for (i32 i = 0; i < layer->m_activeObjectsCount; i++) {
        auto object = layer->m_activeObjects[i];
        if (!object->m_usesAudioScale || object->m_hasNoAudioScale)
            continue;

        float scale = NEUTRAL_AUDIO_SCALE;
        if (object->m_customAudioScale)
            scale = (scale - 0.1f) * (object->m_maxAudioScale - object->m_minAudioScale) + object->m_minAudioScale;
        object->setRScale(scale);
    }
}

void Renderer::updateColorChannels() {
    // Channels that have never been used are white
    std::memset(colorChannels.u_channelColors, 0xff, sizeof(colorChannels.u_channelColors));

    for (auto sprite : layer->m_effectManager->m_colorActionSpriteVector) {
        if (!sprite || sprite->m_colorID < 0 || sprite->m_colorID >= COLOR_CHANNEL_COUNT)
            continue;

        colorChannels.u_channelColors[sprite->m_colorID] = {
            sprite->m_copyColor.r,
            sprite->m_copyColor.g,
            sprite->m_copyColor.b,
            (u8)sprite->m_opacity
        };
    }

    colorChannels.u_channelColors[COLOR_CHANNEL_BLACK] = { 0, 0, 0, 255 };
    colorChannels.u_channelColors[COLOR_CHANNEL_WHITE] = { 255, 255, 255, 255 };

    // Most of the time, there is nothing new here
    if (std::memcmp(&colorChannels, &uploadedColorChannels, sizeof(ColorChannelBuffer)) != 0) {
        colorChannelBuffer->replace(&colorChannels, sizeof(ColorChannelBuffer));
        uploadedColorChannels = colorChannels;
    }
}

void Renderer::updateEnterEffects() {
    const auto& entering = layer->m_gameState.m_enterChannelMap;
    const auto& leaving  = layer->m_gameState.m_exitChannelMap;

    auto effects = reinterpret_cast<u32*>(gameState.u_enterEffects);
    gameState.u_cullScale = 1.0f;

    for (usize i = 0; i < ENTER_CHANNEL_LIMIT; i++) {
        u32 enterEffect = i < entering.size() ? std::clamp(-entering[i], 0, 0xffff) : 0;
        u32 leaveEffect = i < leaving.size()  ? std::clamp(-leaving[i],  0, 0xffff) : 0;

        effects[i] = enterEffect | (leaveEffect << 16);

        if (enterEffect == ENTER_SCALE_OUT_ID || leaveEffect == ENTER_SCALE_OUT_ID)
            hadGrowingObjects = true;

        if (isMovingEnterEffect(enterEffect) || isMovingEnterEffect(leaveEffect)) {
            gameState.u_canObjectsMove = MOVEMENT_ANY;
            hadMovingObjects = true;
        }
    }

    if (areaEffects.hasCustomEnterEffects()) {
        gameState.u_canObjectsMove = MOVEMENT_ANY;
        hadMovingObjects = true;
    }

    // Some of the objects could still be busy with an effect from before
    if (hadGrowingObjects)
        gameState.u_cullScale = ENTER_SCALE_OUT_SIZE;

    if (hadMovingObjects && gameState.u_canObjectsMove == MOVEMENT_NONE)
        gameState.u_canObjectsMove = MOVEMENT_LEFTOVER;
}

void Renderer::updateGameState() {
    auto winSize = CCDirector::get()->getWinSize();
    const auto& state = layer->m_gameState;

    gameState.u_enterCamera          = ccPointToGLM(state.m_cameraLastPosition);
    gameState.u_enterCameraWidth     = layer->m_cameraWidth;
    gameState.u_enterCameraHalfWidth = layer->m_halfCameraWidth;
    gameState.u_enterCenterY         = state.m_cameraLastPosition.y + winSize.height * 0.5f;

    gameState.u_timer      = gameTimer;
    gameState.u_levelTime  = state.m_totalTime;
    gameState.u_audioScale = disableObjectPulse ? NEUTRAL_AUDIO_SCALE : layer->m_player1->m_audioScale;
    gameState.u_frame      = frame;

    gameState.u_varianceShift = areaEffects.getVarianceShift();

    gameState.u_flipCameraX  = state.m_cameraPosition.x;
    gameState.u_flipWidth    = winSize.width / state.m_cameraZoom;
    gameState.u_flipProgress = layer->m_cameraFlip == -1.0f
        ? 1.0f - state.m_levelFlipProgress
        : state.m_levelFlipProgress;

    gameState.u_whitePortals = whitePortals;
    gameState.u_mirrorState  = mirrorState;
    gameState.u_attempt      = attempt;

    gameState.u_isOpacityUsed = isOpacityUsed();

    // Even the objects that can't be seen are put back at the end
    bool isMirroring = (gameState.u_flipProgress > 0.0f && gameState.u_flipProgress < 1.0f) ||
                       (mirrorState & MIRROR_STATE_IS_FINISHED) != 0;

    gameState.u_canObjectsMove = isMirroring ? MOVEMENT_ANY : MOVEMENT_NONE;
    gameState.u_sectionFactor  = vec2 { layer->m_sectionXFactor, layer->m_sectionYFactor };
    gameState.u_activeSections = vec4 {
        layer->m_leftSectionIndex,
        layer->m_bottomSectionIndex,
        layer->m_rightSectionIndex,
        layer->m_topSectionIndex
    };

    // The offsets are how much more fits on the screen while the camera is rotated
    auto areaOffset = glm::vec2(layer->m_cameraWidthOffset, layer->m_cameraHeightOffset) / state.m_cameraZoom;
    auto areaStart  = ccPointToGLM(state.m_cameraLastPosition) - areaOffset * 0.5f;
    auto areaSize   = glm::vec2(layer->m_cameraWidth, layer->m_cameraHeight) + areaOffset;
    gameState.u_activeArea = vec4 { areaStart.x, areaStart.y, areaStart.x + areaSize.x, areaStart.y + areaSize.y };

    auto lightColor = layer->m_lightBGColor;
    gameState.u_lightBGColor = { lightColor.r, lightColor.g, lightColor.b, 255 };

    updateEnterEffects();
}

bool Renderer::isOpacityUsed() const {
    // The level gets drawn into another image first while there are shaders
    return layer->m_shaderLayer && layer->m_shaderLayer->isVisible();
}

glm::dvec2 Renderer::getCameraCenter() const {
    auto winSize = CCDirector::get()->getWinSize();
    const auto& state = layer->m_gameState;

    return glm::dvec2(ccPointToGLM(state.m_cameraPosition)) +
           glm::dvec2(winSize.width, winSize.height) * 0.5 / (double)state.m_cameraZoom;
}

void Renderer::prepareFrame(const kmMat4& mvp) {
    u32 directorFrame = CCDirector::get()->getTotalFrames();
    if (!isOutdated && directorFrame == lastDirectorFrame)
        return;

    PROFILER_SCOPE("Renderer::prepareFrame");

    isOutdated = false;
    lastDirectorFrame = directorFrame;

    // Another level could have used the same shader in the meantime
    currentMVP = {};
    currentDirectQuadStart = INT32_MIN;

    // The game can draw the same thing more than once
    if (isNewFrame)
        frame++;
    isNewFrame = false;

    updateBlendingChannels();
    updateColorChannels();
    areaEffects.updateBuffers();
    updateGameState();
    groupManager.updateBuffers(layer->m_effectManager, getCameraCenter());
    liveSprites.update(nodeTable.getNodes());

    // The layers are usually set up the same way as in the previous frame
    includedExcess = neededExcess;
    neededExcess   = glm::vec4(0.0f);

    firstVisibleArea = VisibleArea(mvp);
    preparedMVP      = mvp;
    cullSprites();

    updateDebugText();
}

// The image doesn't always move together with the camera
#define EXCESS_TOLERANCE 0.02f

void Renderer::includeVisibleArea(const kmMat4& mvp) {
    if (std::memcmp(&mvp, &preparedMVP, sizeof(kmMat4)) == 0)
        return;

    preparedMVP = mvp;

    auto excess = firstVisibleArea.getExcess(VisibleArea(mvp));
    if (excess == glm::vec4(0.0f))
        return;

    neededExcess = glm::max(neededExcess, excess + EXCESS_TOLERANCE);
    if (glm::all(glm::lessThanEqual(excess, includedExcess)))
        return;

    includedExcess = glm::max(includedExcess, neededExcess);

    // Everything before this still has to be drawn with what is in there right now
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT);
    cullSprites();
}

void Renderer::cullSprites() {
    auto visibleArea = firstVisibleArea;
    visibleArea.grow(includedExcess);

    gameState.u_cameraPosition = visibleArea.getPosition();
    gameState.u_cameraRight    = visibleArea.getRight();
    gameState.u_cameraUp       = visibleArea.getUp();
    gameState.u_cameraSize     = visibleArea.getSize();
    gameStateBuffer->replace(&gameState, sizeof(GameStateBuffer));

    if (spriteStore.getChunkCount() > 0) {
        cullingTimer.start();

        gameStateBuffer->bindAsUniformBuffer(GAME_STATE_BUFFER_BINDING);
        colorChannelBuffer->bindAsStorageBuffer(COLOR_CHANNEL_BUFFER_BINDING);
        groupManager.bindBuffers();
        areaEffects.bindBuffers();
        liveSprites.bindForCulling();

        if (spriteStore.hasChunkCulling()) {
            shaders.getChunkCulling().use();
            spriteStore.dispatchChunkCulling();
        }

        shaders.getCulling().use();
        spriteStore.dispatchCulling();

        cullingTimer.stop();
    }

    spriteStore.bindForDrawing();
    liveSprites.bindForDrawing();
}

//// DRAWING ////

void Renderer::drawBatchNode(CCSpriteBatchNode* original, u8 index) {
    kmMat4 projection, modelView, mvp;
    kmGLGetMatrix(KM_GL_PROJECTION, &projection);
    kmGLGetMatrix(KM_GL_MODELVIEW, &modelView);
    kmMat4Multiply(&mvp, &projection, &modelView);

    prepareFrame(mvp);

    auto chunks = spriteStore.getChunkRange(index);
    auto quads  = liveSprites.getRemainingQuads(index);

    if (chunks.count == 0 && quads.count == 0)
        return;

    includeVisibleArea(mvp);
    shaders.getDrawing().use();

    // Most of the nodes are in the same place
    if (std::memcmp(&mvp, &currentMVP, sizeof(kmMat4)) != 0) {
        glUniformMatrix4fv(mvpLocation, 1, GL_FALSE, mvp.mat);
        currentMVP = mvp;
    }

    auto setDirectQuadStart = [&](i32 start) {
        if (currentDirectQuadStart == start)
            return;
        glUniform1i(directQuadStartLocation, start);
        currentDirectQuadStart = start;
    };

    auto blendFunc = original->getBlendFunc();
    ccGLBlendFunc(blendFunc.src, blendFunc.dst);
    ccGLBindTexture2D(original->getTexture()->getName());

    glBindVertexArray(vertexArray);

    if (chunks.count > 0) {
        setDirectQuadStart(-1);
        spriteStore.bindDrawCommands();
        glMultiDrawArraysIndirect(
            GL_TRIANGLES,
            (const void*)(usize)(chunks.start * sizeof(DrawCommand)),
            chunks.count,
            0
        );
    }

    if (quads.count > 0) {
        setDirectQuadStart(quads.start);
        glDrawArrays(GL_TRIANGLES, 0, quads.count * 6);
    }

    glBindVertexArray(0);
}

void Renderer::setEnabled(bool enabled) {
    // There is nothing to go back to when the game doesn't have the objects anymore
    if (!debugToolsEnabled && !enabled)
        return;

    this->enabled = enabled;
    isOutdated = true;

    for (auto& node : batchNodes) {
        node->setVisible(enabled);
        node->getOriginal()->setVisible(!enabled);
    }

    updateDebugText();
}

void Renderer::hideBatchNodes() {
    for (auto& node : batchNodes)
        node->setVisible(false);
}

//// DEBUGGING ////

void Renderer::setDifferenceModeEnabled(bool enabled) {
    if (!debugToolsEnabled)
        return;

    differenceModeEnabled = enabled;
    differenceMode.setActive(enabled);
    if (!enabled)
        setEnabled(true);
}

void Renderer::toggleDebugText() {
    debugTextEnabled = !debugTextEnabled;
    updateDebugText();
}

void Renderer::updateDebugText() {
    std::string text;

    if (differenceModeEnabled)
        text += "Difference mode is enabled (F9 to disable, F7 to hide the level)\n";
    else if (!enabled)
        text += "Bismuth renderer is disabled (F8 to enable)\n";

    if (debugTextEnabled) {
        text += fmt::format("Bismuth renderer {}\n", Mod::get()->getVersion().toVString());
        text += fmt::format("OpenGL {}\n", (const char*)glGetString(GL_VERSION));
        text += fmt::format("{}\n", (const char*)glGetString(GL_RENDERER));
        text += fmt::format(
            "GPU objects: {} ({} not updated by the game)\n",
            spriteStore.getObjectCount(), reducedObjectCount
        );
        text += fmt::format("GPU sprites: {} in {} chunks\n", spriteStore.getSpriteCount(), spriteStore.getChunkCount());
        text += fmt::format("Group combinations: {}\n", groupManager.getGroupCombinationCount());
        text += fmt::format("Game objects: {} ({} active)\n", spriteStore.getLiveObjectCount(), layer->m_activeObjectsCount);
        text += fmt::format("Game sprites: {}\n", liveSprites.getQuadCount());

        if (debugToolsEnabled)
            text += "\nDebug tools enabled, all optimizations disabled\n";
        text += "\nPress F3 to hide this screen\n";
    }

    debugText->setText(text);

    // This gets drawn after everything else, it would show up as a difference otherwise
    if (differenceModeEnabled)
        debugText->setVisible(false);
}

DECLARE_HOTKEY(KEY_F3, {
    if (currentRenderer)
        currentRenderer->toggleDebugText();
})

DECLARE_HOTKEY(KEY_F8, {
    if (currentRenderer)
        currentRenderer->setEnabled(!currentRenderer->isEnabled());
})

DECLARE_HOTKEY(KEY_F9, {
    if (currentRenderer)
        currentRenderer->setDifferenceModeEnabled(!currentRenderer->isDifferenceModeEnabled());
})

DECLARE_HOTKEY(KEY_F7, {
    auto differenceMode = currentRenderer ? currentRenderer->getDifferenceMode() : nullptr;
    if (differenceMode)
        differenceMode->toggleBackdrop();
})

