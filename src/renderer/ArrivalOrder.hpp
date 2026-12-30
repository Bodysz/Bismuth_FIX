#pragma once

#include <map>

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

    // Turns a group on or off once the right side of the screen has reached the position
    struct Toggle {
        float position;
        bool isOn;
    };

    /*
        How far the right side of the screen gets ahead of everything that moves with the same groups,
        for every step of the level. An object is on the screen once this is more than its own position.
    */
    using Lead = std::vector<float>;

    void findTriggers(PlayLayer* layer);
    void addToggle(EffectGameObject* trigger);

    // When the right side of the screen is at every step of the level
    void findTimes(float levelLength);
    float getTime(float position) const;
    float getPosition(float time) const;

    // How far a group has moved to the right at every step of the level
    const std::vector<float>& getOffsets(i32 group);
    // Rotate triggers take a number for every group they turn around an object, each time the game updates
    void countRotations();

    // Returns nullptr if nothing moves the object to the side
    const Lead* getLead(GameObject* object);

    // Where the right side of the screen is once it reaches an object that starts at 'left'
    float findMeeting(const Lead& lead, float left) const;

    /*
        Objects of a group that's turned on later than that enter all at once.
        The position is the one they would have entered at.
    */
    float waitForGroups(GameObject* object, float position) const;

    Entrance getEntrance(GameObject* object);

    static u32 getColumn(float x);

private:
    PlayLayer* layer;
    float startPosition;
    // Distance between the player and the right side of the screen
    float playerDistance;
    u32 start = 0;

    std::unordered_map<i32, std::vector<Toggle>> toggles;

    std::vector<EffectGameObject*> rotations;
    std::unordered_map<i32, std::vector<EffectGameObject*>> moves;
    std::unordered_map<i32, std::vector<float>> offsets;
    std::map<std::vector<i32>, Lead> leads;
    // Objects next to each other usually have the same groups
    std::vector<i32> lastGroups;
    const Lead* lastLead = nullptr;
    std::vector<float> times;

    // How many numbers go to something that isn't sorted by them, for every step of the level
    std::vector<u32> otherCounts;
    // How many numbers have been given out by the time the screen reaches a column
    std::vector<u32> columnCounts;
};
