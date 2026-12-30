#include "common.hpp"

#include <Geode/modify/GJBaseGameLayer.hpp>
#include <unordered_map>
#include <unordered_set>

using namespace geode::prelude;

// Below this, looking through the whole group is faster than anything else
#define MIN_OBJECTS_FOR_LOOKUP 8

#define MAX_GROUPS_PER_OBJECT 10

/*
    Groups that get rotated, scaled or followed have all of their objects moved to the list of
    static objects when a level starts. The game does that one object at a time, and goes through
    both lists every time to find it. Here they are only collected first, so that it's enough to
    go through the lists once.
*/
class StaticObjects {
public:
    explicit StaticObjects(GJBaseGameLayer* layer)
        : layer(layer), objects(layer->m_groups.size()) {}

    void add(GameObject* object) {
        if (!object->m_isDecoration2)
            return;

        object->m_isDecoration2 = false;

        for (i32 i = 0; i < object->m_groupCount; i++) {
            i32 id = i < MAX_GROUPS_PER_OBJECT && object->m_groups ? (*object->m_groups)[i] : 0;
            id = std::clamp<i32>(id, 0, objects.size() - 1);

            if (objects[id].empty())
                groupIds.push_back(id);

            createList(layer->m_staticGroups,    layer->m_staticGroupDict,    id);
            createList(layer->m_optimizedGroups, layer->m_optimizedGroupDict, id);
            objects[id].push_back(object);
        }
    }

    void finish() {
        for (i32 id : groupIds)
            moveObjects(objects[id], layer->m_optimizedGroups[id], layer->m_staticGroups[id]);
    }

private:
    static void createList(std::vector<CCArray*>& lists, CCDictionary* dictionary, i32 id) {
        if (lists[id])
            return;

        auto list = CCArray::create();
        dictionary->setObject(list, id);
        lists[id] = list;
    }

    static void moveObjects(const std::vector<GameObject*>& objects, CCArray* from, CCArray* to) {
        if (objects.size() < MIN_OBJECTS_FOR_LOOKUP) {
            for (auto object : objects) {
                if (!to->containsObject(object))
                    to->addObject(object);
                from->removeObject(object);
            }
            return;
        }

        // An object can have the same group more than once
        std::unordered_map<CCObject*, u32> counts;
        counts.reserve(objects.size());
        for (auto object : objects)
            counts[object]++;

        std::unordered_set<CCObject*> existing;
        existing.reserve(objects.size());
        for (auto object : CCArrayExt<CCObject*, false>(to)) {
            if (counts.contains(object))
                existing.insert(object);
        }

        for (auto object : objects) {
            if (existing.insert(object).second)
                to->addObject(object);
        }

        auto data = from->data;
        u32 count = 0;

        for (u32 i = 0; i < data->num; i++) {
            auto object = data->arr[i];
            auto it = counts.find(object);

            if (it != counts.end() && it->second > 0) {
                it->second--;
                object->release();
            } else
                data->arr[count++] = object;
        }

        data->num = count;
    }

    GJBaseGameLayer* layer;
    std::vector<std::vector<GameObject*>> objects;
    std::vector<i32> groupIds;
};

static StaticObjects* staticObjects = nullptr;

class $modify(GroupLoadingLayer, GJBaseGameLayer) {
    void optimizeMoveGroups() {
        if (!Mod::get()->getSettingValue<bool>("fast_loading"))
            return GJBaseGameLayer::optimizeMoveGroups();

        StaticObjects objects(this);

        staticObjects = &objects;
        GJBaseGameLayer::optimizeMoveGroups();
        staticObjects = nullptr;

        objects.finish();
    }

    void moveObjectToStaticGroup(GameObject* object) {
        if (staticObjects)
            staticObjects->add(object);
        else
            GJBaseGameLayer::moveObjectToStaticGroup(object);
    }
};
