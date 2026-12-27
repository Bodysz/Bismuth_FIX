#pragma once

#include <Geode/Geode.hpp>
#include <common.hpp>
#include <array>
#include <map>
#include <random>
#include <unordered_map>
#include "AreaTargets.hpp"
#include "Buffer.hpp"
#include "GroupManager.hpp"
#include "../../resources/shaders/headers/shared.h"

/*
    Keeps track of all the area triggers and custom enter effects that
    are active and sends them to the GPU, which then applies them to
    every object.

    The game still updates the effects themselves. While it does so, this
    takes note of where they are and what they are doing.
*/
class AreaEffects {
public:
    AreaEffects(GJBaseGameLayer* layer, GroupManager& groupManager);

    // Returns the area info that has to be stored together with the object
    u32 addObject(GameObject* object, const AreaTargets& targets);

    /*
        Has to be called for objects that are affected by something and that
        the game still wants to know the position of, even if it doesn't draw
        them. This makes sure that both of them use the same random values.
    */
    void trackObject(GameObject* object);

    // Tells which index an object has on the GPU, has to be called for all the ones that have one
    void setInstance(GameObject* object, u32 instance);

    inline bool hasClusters() const { return !clusterIndices.empty(); }

    // Has to be called after the group manager has got all of its objects
    void finish(const AreaTargets& targets);

    //// EVENTS ////

    // Everything that gets updated between these belongs to effects of this type
    void beginUpdate(GJAreaActionType type);
    void endUpdate();

    void onUpdate(EnterEffectInstance* instance);

    void reset();

    // Has to be called before the game updates its objects
    void beginFrame();

    // Has to be called after the game has restarted all of its objects
    void shuffleVariance();

    inline u32 getVarianceShift() const { return varianceShift; }

    //// DRAWING ////

    // Sends everything that changed to the GPU
    void updateBuffers();

    void bindBuffers();

    // Whether there are enter effects that could do anything to an object
    inline bool hasCustomEnterEffects() const { return hasEnterEffects; }

private:
    // Tells which objects are affected by an effect
    struct Affected {
        u32 type = 0;
        // Either the index of a target or a group
        i32 targetIndex = 0;
        i32 groupId = 0;
        // Only for enter effects
        i32 enterList = -1;

        auto operator<=>(const Affected&) const = default;
    };

    struct ActiveEffect {
        Affected affected;
        AreaEffect effect;
    };

    using ListIndices = std::vector<u32>;

    AreaEffect createEffect(EnterEffectInstance* instance, u32 type, const glm::vec2& center);

    glm::vec2 getCenter(EnterEffectInstance* instance, GJAreaActionType type) const;

    // Finds out how far away from the center the game looks for objects
    void limitSections(AreaEffect& effect, EnterEffectInstance* instance, const glm::vec2& center) const;

    void setCurve(AreaEffect& effect, EnterEffectObject* object);

    float getReach(const AreaEffect& effect);

    void addEnterEffects();

    void updateCurves();

    void updateLists();

private:
    GJBaseGameLayer* layer;
    GroupManager& groupManager;

    //// OBJECTS ////

    std::vector<AreaCluster> clusters;
    std::unordered_map<GameObject*, u32> clusterIndices;
    UPtr<Buffer> clusterBuffer = nullptr;

    // Parents that are drawn by the game, together with the index of their cluster
    std::vector<std::pair<GameObject*, u32>> liveParents;

    // Every list that has to be changed when a target is affected
    std::map<AreaTargets::Target, ListIndices> targetLists;
    std::unordered_map<GroupID, ListIndices> groupLists;
    u32 classCount = 0;

    // Together with the index they started with
    std::vector<std::pair<GameObject*, u32>> trackedObjects;
    std::minstd_rand random { std::random_device {}() };
    u32 varianceShift = 0;

    // The game only fades objects once per step, and forgets about it if there hasn't been a new one
    u32 lastStep = UINT32_MAX;
    bool isSameStep = false;

    // The right side of the screen, custom enter effects don't know yet if the zoom has just changed
    float enterEdge = 0.0f;

    //// EFFECTS ////

    bool isUpdating = false;
    GJAreaActionType currentType = GJAreaActionType::Move;

    // Ordered the way they are applied
    std::array<std::vector<ActiveEffect>, AREA_TYPE_COUNT> activeEffects;
    std::vector<ActiveEffect> enterEffects;
    bool hasEnterEffects = false;

    std::vector<AreaEffect> effects;
    std::vector<AreaEffect> uploadedEffects;

    // The lists only have to be made again if one of these is different
    std::vector<Affected> affected;
    std::vector<Affected> listedAffected;
    std::vector<float> listedReaches;
    std::vector<u32> lists;
    UPtr<Buffer> effectBuffer = nullptr;

    //// CURVES ////

    // The random values followed by all the easing curves
    std::vector<float> curves;
    float maxVariance = 1.0f;

    // Easings that the game doesn't have a curve for, by their type and rate
    std::map<std::pair<int, float>, u32> directCurves;
    std::vector<float> directCurveValues;

    // How far the curves go past their end
    std::unordered_map<u32, float> curveReaches;
    UPtr<Buffer> curveBuffer = nullptr;
};
