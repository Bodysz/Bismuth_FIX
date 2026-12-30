#include "RendererShaders.hpp"
#include "common.hpp"

using namespace geode::prelude;

RendererShaders& RendererShaders::get() {
    // The game has already closed its window by the time this would be destroyed
    static auto instance = new RendererShaders;
    return *instance;
}

bool RendererShaders::start() {
    chunkCulling  = Shader::startCompute("chunkCulling.comp");
    culling       = Shader::startCompute("objectCulling.comp");
    drawing       = Shader::start("objectDrawing.vert", "objectDrawing.frag");
    visiblePixels = Shader::startCompute("visiblePixels.comp");

    if (!chunkCulling || !culling || !drawing) {
        clear();
        return false;
    }

    startTime  = getTime();
    hasStarted = true;
    return true;
}

bool RendererShaders::isReady() const {
    for (auto shader : { chunkCulling.get(), culling.get(), drawing.get(), visiblePixels.get() }) {
        if (shader && !shader->isReady())
            return false;
    }
    return true;
}

void RendererShaders::compileInBackground() {
    if (hasStarted || !enableBackgroundCompilation() || !start())
        return;

    checkProgress();
}

void RendererShaders::checkProgress() {
    // The player could already be in a level
    if (!hasStarted || isLoaded)
        return;

    if (isReady())
        load();
    else
        queueInMainThread([this] { checkProgress(); });
}

bool RendererShaders::load() {
    forgetLostShaders();

    if (isLoaded)
        return true;
    if (!hasStarted && !start())
        return false;

    if (!chunkCulling->finish() || !culling->finish() || !drawing->finish()) {
        clear();
        return false;
    }

    if (visiblePixels && !visiblePixels->finish())
        visiblePixels = nullptr;

    isLoaded = true;
    log::debug("Shaders ready after {} ms", (getTime() - startTime) / 1000000);
    return true;
}

// Switching between fullscreen and windowed mode gives the game a new OpenGL context
void RendererShaders::forgetLostShaders() {
    if (!hasStarted || (chunkCulling->exists() && culling->exists() && drawing->exists()))
        return;

    for (auto shader : { chunkCulling.get(), culling.get(), drawing.get(), visiblePixels.get() }) {
        if (shader)
            shader->abandon();
    }

    clear();
}

void RendererShaders::clear() {
    chunkCulling  = nullptr;
    culling       = nullptr;
    drawing       = nullptr;
    visiblePixels = nullptr;

    hasStarted = false;
    isLoaded   = false;
}
