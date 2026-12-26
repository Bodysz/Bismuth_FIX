#pragma once

#include <Geode/binding/GameObject.hpp>
#include <common.hpp>

/*
    A set of objects that is very quick to look something up in.
    The game numbers the objects of a level one after the other.
*/
class ObjectSet {
public:
    inline void insert(GameObject* object) {
        if (object->m_uniqueID < 0)
            return;

        usize index = object->m_uniqueID;
        if (index >= bits.size() * 64)
            bits.resize(std::max(bits.size() * 2, index / 64 + 1));

        bits[index / 64] |= (u64)1 << (index % 64);
    }

    inline void erase(GameObject* object) {
        if (contains(object))
            bits[object->m_uniqueID / 64] &= ~((u64)1 << (object->m_uniqueID % 64));
    }

    inline bool contains(GameObject* object) const {
        // Negative numbers end up being very large ones
        usize index = (u32)object->m_uniqueID;
        return index < bits.size() * 64 && ((bits[index / 64] >> (index % 64)) & 1);
    }

private:
    std::vector<u64> bits;
};
