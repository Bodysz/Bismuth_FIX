#pragma once

#include <Geode/Geode.hpp>
#include <common.hpp>
#include <map>
#include "AreaEffects.hpp"
#include "BatchNodeTable.hpp"
#include "Buffer.hpp"
#include "DebugText.hpp"
#include "DifferenceMode.hpp"
#include "GroupManager.hpp"
#include "LiveSprites.hpp"
#include "ObjectClassifier.hpp"
#include "ObjectSet.hpp"
#include "RendererShaders.hpp"
#include "SpriteStore.hpp"
#include "TriggerTracker.hpp"
#include "VisibleArea.hpp"
#include "../utils/GPUTimer.hpp"
#include "../utils/LoadingTimes.hpp"

class Renderer;

/*
    Every batch node of the game has a node like this right
    after it, which draws everything that would be in there.
*/
class RendererBatchNode : public cocos2d::CCNode {
public:
    static RendererBatchNode* create(Renderer* renderer, cocos2d::CCSpriteBatchNode* original, u8 index);

    void draw() override;

    inline cocos2d::CCSpriteBatchNode* getOriginal() const { return original; }

    // Nothing gets drawn after this
    inline void removeRenderer() { renderer = nullptr; }

private:
    Renderer* renderer = nullptr;
    cocos2d::CCSpriteBatchNode* original = nullptr;
    u8 index = 0;
};

class Renderer : public cocos2d::CCNode {
public:
    ~Renderer() override;

    // Returns nullptr if the level can't be drawn by the renderer
    static Renderer* create(PlayLayer* layer);

    /*
        Returns the current renderer. If the game
        is not in a PlayLayer, this returns nullptr.
    */
    static Renderer* get();

    // Only returns the current renderer if it belongs to this layer
    static Renderer* get(cocos2d::CCNode* layer);

    void update(float dt) override;

    // Has to be called every time the level restarts
    void reset();

    /*
        Restarting a level takes long if it has a lot of objects, because
        every single one of them gets put back to where it was. This only
        leaves the ones that could have changed until it's done.
    */
    template <typename F>
    void restartLevel(F&& restart) {
        auto objects = layer->m_objects;
        if (remainingObjects)
            layer->m_objects = remainingObjects;

        restart();

        layer->m_objects = objects;
        areaEffects.shuffleVariance();
    }

    void drawBatchNode(cocos2d::CCSpriteBatchNode* original, u8 index);

    // Removes objects that are drawn by the GPU from the active objects
    void filterActiveObjects();

    // Resets the size of objects if they are not supposed to pulse
    void stopObjectPulse();

    // The level disappears when leaving it in some cases
    void hideBatchNodes();

    void setEnabled(bool enabled);

    inline bool isEnabled() const { return enabled; }

    inline PlayLayer* getPlayLayer() const { return layer; }
    inline GroupManager& getGroupManager() { return groupManager; }
    inline TriggerTracker& getTriggerTracker() { return triggerTracker; }
    inline AreaEffects& getAreaEffects() { return areaEffects; }
    inline SpriteStore& getSpriteStore() { return spriteStore; }
    inline LiveSprites& getLiveSprites() { return liveSprites; }
    inline const BatchNodeTable& getNodeTable() const { return nodeTable; }

    inline float getGameTimer() const { return gameTimer; }

    // What 'u_frame' is going to be the next time something gets drawn
    inline u32 getNextFrame() const { return frame + (isNewFrame ? 1 : 0); }

    //// DEBUGGING ////

    inline bool isDebugToolsEnabled() const { return debugToolsEnabled; }

    inline DifferenceMode* getDifferenceMode() {
        return differenceModeEnabled ? &differenceMode : nullptr;
    }

    inline bool isDifferenceModeEnabled() const { return differenceModeEnabled; }
    void setDifferenceModeEnabled(bool enabled);

    void toggleDebugText();

    inline DebugText* getDebugText() const { return debugText; }

    // The part of the level that is on screen
    inline const VisibleArea& getVisibleArea() const { return firstVisibleArea; }

    // Black sprites can still change how the image looks if that is the case
    bool isOpacityUsed() const;

private:
    Renderer(PlayLayer* layer);

    bool init() override;

    bool checkOpenGLSupport();

    void addObjects(LoadingTimes& times);

    void createBatchNodes();

    // Finds the colors that depend on whether a portal or its back is found first
    void findPortalColors();

    // Finds the color channels that could start or stop blending
    void findVariableChannels();

    ChannelSet getBlendingChannels(GJEffectManager* effectManager) const;

    /*
        Prepares everything to be drawn. This happens right before the
        first batch node is drawn, so that the camera is always up to date.
    */
    glm::dvec2 getCameraCenter() const;

    void prepareFrame(const kmMat4& mvp);

    /*
        Shaders can leave out some of the layers. These are not drawn into
        the same image as the other ones, so they show less of the level.
    */
    void includeVisibleArea(const kmMat4& mvp);

    // Finds everything that is in the visible area
    void cullSprites();

    // Keeps track of what mirror portals are doing to the objects
    void updateMirrorState();

    void updateWhitePortals();

    void updateBlendingChannels();

    void updateColorChannels();

    void updateGameState();

    void updateEnterEffects();

    void updateDebugText();

private:
    PlayLayer* layer;

    bool enabled = false;
    bool debugToolsEnabled = false;
    bool disableObjectPulse = false;
    bool debugTextEnabled = false;
    bool differenceModeEnabled = false;

    double gameTimer = 0.0;

    // Whether the game has changed something since the last time it was drawn
    bool isOutdated = true;
    u32 lastDirectorFrame = 0;

    // Only counts the ones where the game has updated its objects
    u32 frame = 2;
    bool isNewFrame = false;

    // The order matters here
    BatchNodeTable nodeTable;
    GroupManager groupManager;
    LiveSprites liveSprites;
    SpriteStore spriteStore;
    TriggerTracker triggerTracker;
    AreaEffects areaEffects;

    ObjectSet gpuObjects;
    u32 reducedObjectCount = 0;

    // The number that every color key of a portal has in the shader
    std::unordered_map<i32, u32> portalColors;
    u32 whitePortals = 0;

    // Whether there has been an enter effect that moves or scales up objects in this attempt
    bool hadMovingObjects  = false;
    bool hadGrowingObjects = false;

    u32 attempt = 1;

    // Same as 'u_mirrorState' in the shader
    u32 mirrorState   = 0;
    u32 mirrorAttempt = 0;

    // Everything that isn't entirely up to the GPU
    geode::Ref<cocos2d::CCArray> remainingObjects = nullptr;

    std::vector<geode::Ref<RendererBatchNode>> batchNodes;

    std::vector<i32> usedChannels;
    ChannelSet blendingChannels;
    ChannelSet variableChannels;

    RendererShaders& shaders = RendererShaders::get();
    i32 mvpLocation = -1;
    i32 directQuadStartLocation = -1;

    // What can be seen of the first layer that gets drawn
    VisibleArea firstVisibleArea;
    kmMat4 preparedMVP = {};

    // How much more there is to see of the other ones
    glm::vec4 includedExcess = glm::vec4(0.0f);
    glm::vec4 neededExcess   = glm::vec4(0.0f);

    // What the drawing shader has been told the last time
    kmMat4 currentMVP = {};
    i32 currentDirectQuadStart = INT32_MIN;

    u32 vertexArray = 0;

    ColorChannelBuffer colorChannels = {};
    ColorChannelBuffer uploadedColorChannels = {};
    UPtr<Buffer> colorChannelBuffer = nullptr;

    GameStateBuffer gameState = {};
    UPtr<Buffer> gameStateBuffer = nullptr;

    DebugText* debugText = nullptr;
    DifferenceMode differenceMode;
    GPUTimer cullingTimer { "Culling time" };
};
