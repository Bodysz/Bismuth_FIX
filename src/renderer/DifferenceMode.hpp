#pragma once

#include <common.hpp>
#include <optional>
#include "DifferenceReport.hpp"
#include "Shader.hpp"

class Renderer;

class DifferenceMode {
public:
    ~DifferenceMode();
    inline DifferenceMode(Renderer& renderer)
        : renderer(renderer) {}

    void drawSceneHook();

    // Without the backdrop, everything that is the same is completely black
    inline void toggleBackdrop() { hasBackdrop = !hasBackdrop; }

    // Has to be called whenever the mode is turned on or off
    void setActive(bool active);

private:
    struct Framebuffer {
        u32 id = 0;
        u32 texture = 0;
        u32 depthStencil = 0;
    };

    static Framebuffer createFramebuffer(u32 width, u32 height);
    static void destroyFramebuffer(Framebuffer& framebuffer);

    void drawScene(const Framebuffer& framebuffer);

    std::vector<u8> readFrame(const Framebuffer& framebuffer) const;

    // Tells if the scene that has just been drawn has to be written down
    bool isReportDue();

    void prepare(u32 width, u32 height);

    void destroyFramebuffers();

private:
    Renderer& renderer;

    float intensity = 5.0;
    float backdropIntensity = 0.2;
    bool hasBackdrop = true;

    u32 width = 0;
    u32 height = 0;

    Framebuffer vanillaFrame;
    Framebuffer bismuthFrame;

    UPtr<Shader> shader = nullptr;
    std::optional<DifferenceReport> report;
};
