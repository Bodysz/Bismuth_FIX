#pragma once

#include <Geode/Geode.hpp>
#include <common.hpp>

/*
    Objects always have the same place among everything else with the same z order.
    Glow and color sprites don't: whenever the game puts one of them in a batch node,
    it gets the next number. So where they are drawn depends on when their object has
    entered the screen, and on how many others did so before.
*/
class ArrivalOrder {
public:
    ArrivalOrder(PlayLayer* layer);

    /*
        Finds the number the color sprite of every object gets, starting from the beginning
        of the attempt. Only the ones in 'separate' are in a batch node on their own,
        all the others have a zero.
    */
    std::vector<u32> findNumbers(const std::vector<GameObject*>& objects, const std::vector<bool>& separate);

    // The next attempt continues from where this one has ended
    void finishAttempt(float screenRight);

    // All the numbers of this attempt come after this one
    inline u32 getStart() const { return start; }

private:
    struct Entrance {
        // Where the right side of the screen has to be
        i32 position;
        u32 section;
        u32 index;
    };

    Entrance getEntrance(GameObject* object) const;

    static u32 getColumn(float x);

private:
    float startPosition;
    u32 start = 0;

    // How many numbers have been given out by the time the screen reaches a column
    std::vector<u32> columnCounts;
};
