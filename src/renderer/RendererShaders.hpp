#pragma once

#include "Shader.hpp"

/*
    The shaders of the renderer, they stay around for as long as the game is running.

    Drivers need several seconds to compile them. The result is remembered, but it's gone
    after every update of the mod or of the driver. So this already starts while the game is
    loading, otherwise the first level would have to wait for it.
*/
class RendererShaders {
public:
    static RendererShaders& get();

    // Only does something if the driver is able to work on its own in the meantime
    void compileInBackground();

    // Waits for the driver if it isn't done yet
    bool load();

    inline Shader& getChunkCulling() { return *chunkCulling; }
    inline Shader& getCulling()      { return *culling; }
    inline Shader& getDrawing()      { return *drawing; }

    // This one is not needed to draw a level, so it could be missing
    inline Shader* getVisiblePixels() { return visiblePixels.get(); }

private:
    bool start();
    bool isReady() const;
    void checkProgress();
    void forgetLostShaders();
    void clear();

    UPtr<Shader> chunkCulling  = nullptr;
    UPtr<Shader> culling       = nullptr;
    UPtr<Shader> drawing       = nullptr;
    UPtr<Shader> visiblePixels = nullptr;

    bool hasStarted = false;
    bool isLoaded   = false;

    u64 startTime = 0;
};
