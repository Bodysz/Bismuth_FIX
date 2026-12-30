#pragma once

// Checks which mods look at everything that gets created. Returns false if one of them
// changes objects in a way that depends on when they are created.
bool updateObjectWatchers();

// Whether a texture pack changes the objects of a level
bool areObjectsChangedByPack();

// While this exists, objects aren't shown to the mods that don't need them
class ObjectCreationScope {
public:
    ObjectCreationScope();
    ~ObjectCreationScope();
};
