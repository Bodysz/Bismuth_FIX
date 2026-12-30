#pragma once

#include "common.hpp"
#include <xmmintrin.h>

/*
    The objects of a level are spread all over the memory, so nearly all of the time it takes to
    go through them is spent waiting for it. This asks for the next ones ahead of time.
*/
class ObjectPrefetcher {
public:
    explicit ObjectPrefetcher(cocos2d::CCArray* objects)
        : objects(objects->data) {}

    // Has to be called once for every object
    void advance() {
        if (auto object = getObject(OBJECT_DISTANCE))
            prefetch(object, sizeof(GameObject));

        if (auto object = getObject(CHILD_DISTANCE)) {
            prefetch(object->m_colorSprite, sizeof(cocos2d::CCSprite));
            prefetch(object->m_glowSprite,  sizeof(cocos2d::CCSprite));
        }

        index++;
    }

private:
    static constexpr u32 OBJECT_DISTANCE = 6;
    static constexpr u32 CHILD_DISTANCE  = 3;
    static constexpr usize CACHE_LINE_SIZE = 64;

    GameObject* getObject(u32 distance) const {
        return index + distance < objects->num
            ? static_cast<GameObject*>(objects->arr[index + distance])
            : nullptr;
    }

    static void prefetch(const void* data, usize size) {
        if (!data)
            return;

        for (usize i = 0; i < size; i += CACHE_LINE_SIZE)
            _mm_prefetch((const char*)data + i, _MM_HINT_T0);
    }

    cocos2d::_ccArray* objects;
    u32 index = 0;
};
