#pragma once

#include <common.hpp>

// In seconds, there's no need to draw frames any faster than this while something is loading
#define SHORTEST_FRAME 0.006

// The rest is needed to draw everything
#define USABLE_FRAME_PART 0.8

/*
    How long a part of something bigger can take in one frame, in nanoseconds.
    It ends right before the screen refreshes, anything else would be spent waiting.
*/
inline u64 getStepTime() {
    auto app = cocos2d::CCApplication::get();

    double interval = app->getVerticalSyncEnabled()
        ? app->m_fVsyncInterval
        : cocos2d::CCDirector::get()->getAnimationInterval();
    interval = std::clamp(interval, 0.001, 0.05);

    double frame = std::ceil(SHORTEST_FRAME / interval) * interval;
    return (u64)(frame * USABLE_FRAME_PART * 1e9);
}
