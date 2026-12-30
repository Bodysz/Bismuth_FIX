#include "common.hpp"
#include "utils/StepTime.hpp"

#include <Geode/modify/CCDelayTime.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/PlayLayer.hpp>

using namespace geode::prelude;

// Both of these are in seconds
#define ORIGINAL_FADE_TIME 0.5f
#define FADE_TIME          0.2f

static bool isSettingUp = false;

static u64 startTime = 0;

static bool isFastLoadingEnabled() {
    return Mod::get()->getSettingValue<bool>("fast_loading");
}

static u64 getMilliseconds() {
    return getTime() / 1000000;
}

class $modify(LoadingPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        startTime = getMilliseconds();
        return PlayLayer::init(level, dontCreateObjects);
    }

    /*
        The game creates a few objects and then waits for the next frame, up to 100 times.
        With a high amount of objects that's not a lot of them, and with a low amount
        nearly all of the time is spent waiting for the screen.
    */
    void processCreateObjectsFromSetup() {
        u64 now = getTime();
        u64 end = now + (isFastLoadingEnabled() ? getStepTime() : 0);
        u64 duration;

        do {
            u64 start = now;
            PlayLayer::processCreateObjectsFromSetup();
            now      = getTime();
            duration = now - start;
        } while (m_loadingProgress < 1.0f && now + duration <= end);
    }

    void setupHasCompleted() {
        u64 setupTime = getMilliseconds();

        isSettingUp = true;
        PlayLayer::setupHasCompleted();
        isSettingUp = false;

        u64 now = getMilliseconds();
        log::debug(
            "Level loaded in {} ms: {} objects in {} ms, setup {} ms",
            now - startTime, m_objects->count(), setupTime - startTime, now - setupTime
        );
    }
};

class $modify(LoadingCCDelayTime, CCDelayTime) {
    static CCDelayTime* create(float duration) {
        // The player starts moving after a second. It includes the fade, so it has to be shorter as well.
        if (isSettingUp && duration >= 1.0f && isFastLoadingEnabled())
            duration -= ORIGINAL_FADE_TIME - FADE_TIME;

        return CCDelayTime::create(duration);
    }
};

class $modify(LoadingCCDirector, CCDirector) {
    bool replaceScene(CCScene* scene) {
        auto fade  = typeinfo_cast<CCTransitionFade*>(scene);
        auto level = fade && fade->m_pInScene ? fade->m_pInScene->getChildByType<PlayLayer>(0) : nullptr;

        if (level && fade->m_fDuration == ORIGINAL_FADE_TIME && isFastLoadingEnabled())
            fade->m_fDuration = FADE_TIME;

        return CCDirector::replaceScene(scene);
    }
};
