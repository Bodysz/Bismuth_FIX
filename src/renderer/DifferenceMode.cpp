#include "Renderer.hpp"

using namespace geode::prelude;

DifferenceMode::~DifferenceMode() {
    setActive(false);
    destroyFramebuffers();
}

void DifferenceMode::drawScene(const Framebuffer& framebuffer) {
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer.id);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    kmGLPushMatrix();
    CCDirector::get()->getRunningScene()->visit();
    kmGLPopMatrix();
}

void DifferenceMode::drawSceneHook() {
    // The level could be gone after drawing the scene
    Ref<Renderer> keepAlive = &renderer;

    // The size of the window is not always the same as the one the game draws with
    std::array<i32, 4> viewport;
    glGetIntegerv(GL_VIEWPORT, viewport.data());
    u32 viewportWidth  = std::max(viewport[0] + viewport[2], 1);
    u32 viewportHeight = std::max(viewport[1] + viewport[3], 1);

    if (width != viewportWidth || height != viewportHeight)
        prepare(viewportWidth, viewportHeight);

    i32 screenFramebuffer = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &screenFramebuffer);

    renderer.setEnabled(false);
    drawScene(vanillaFrame);

    // The game doesn't always draw the same thing twice either, that's not our fault
    std::vector<u8> firstFrame;
    bool isDue = isReportDue();
    if (isDue) {
        firstFrame = readFrame(vanillaFrame);
        drawScene(vanillaFrame);
    }

    renderer.setEnabled(true);
    drawScene(bismuthFrame);

    if (isDue)
        report->add(firstFrame, readFrame(vanillaFrame), readFrame(bismuthFrame), width, height);

    glBindFramebuffer(GL_FRAMEBUFFER, screenFramebuffer);

    storeVAO();

    // The game remembers which textures are in use
    ccGLBindTexture2DN(1, bismuthFrame.texture);
    ccGLBindTexture2DN(0, vanillaFrame.texture);
    glActiveTexture(GL_TEXTURE0);

    shader->use();
    shader->setInt("u_vanillaFrame", 0);
    shader->setInt("u_bismuthFrame", 1);
    shader->setFloat("u_intensity", intensity);
    shader->setFloat("u_backdropIntensity", hasBackdrop ? backdropIntensity : 0.0f);

    ccGLBlendFunc(GL_ONE, GL_ZERO);
    drawFullscreenQuad();

    restoreVAO();

    auto debugText = renderer.getDebugText();
    debugText->setVisible(true);
    kmGLPushMatrix();
    debugText->visit();
    kmGLPopMatrix();
    debugText->setVisible(false);

    CCDirector::get()->getOpenGLView()->swapBuffers();
}

bool DifferenceMode::isReportDue() {
    if (!report)
        report.emplace(renderer);

    // Nothing changes while the game is paused
    return !renderer.getPlayLayer()->m_isPaused && report->isDue();
}

std::vector<u8> DifferenceMode::readFrame(const Framebuffer& framebuffer) const {
    std::vector<u8> pixels((usize)width * height * 4);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer.id);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    return pixels;
}

DifferenceMode::Framebuffer DifferenceMode::createFramebuffer(u32 width, u32 height) {
    Framebuffer ret;

    glGenTextures(1, &ret.texture);
    ccGLBindTexture2D(ret.texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    // Nodes that clip their content need a stencil buffer
    glGenRenderbuffers(1, &ret.depthStencil);
    glBindRenderbuffer(GL_RENDERBUFFER, ret.depthStencil);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);

    glGenFramebuffers(1, &ret.id);
    glBindFramebuffer(GL_FRAMEBUFFER, ret.id);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ret.texture, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, ret.depthStencil);
    return ret;
}

void DifferenceMode::destroyFramebuffer(Framebuffer& framebuffer) {
    if (framebuffer.id)           glDeleteFramebuffers(1, &framebuffer.id);
    if (framebuffer.texture)      ccGLDeleteTexture(framebuffer.texture);
    if (framebuffer.depthStencil) glDeleteRenderbuffers(1, &framebuffer.depthStencil);
    framebuffer = {};
}

void DifferenceMode::prepare(u32 width, u32 height) {
    i32 previousFramebuffer = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFramebuffer);

    destroyFramebuffers();
    vanillaFrame = createFramebuffer(width, height);
    bismuthFrame = createFramebuffer(width, height);
    this->width  = width;
    this->height = height;

    glBindFramebuffer(GL_FRAMEBUFFER, previousFramebuffer);

    if (!shader)
        shader = Shader::create("fullscreen.vert", "differenceMode.frag");
}

void DifferenceMode::destroyFramebuffers() {
    destroyFramebuffer(vanillaFrame);
    destroyFramebuffer(bismuthFrame);
}

static DifferenceMode* getActiveMode() {
    auto renderer = Renderer::get();
    return renderer ? renderer->getDifferenceMode() : nullptr;
}

static Hook* enterEffectHook = nullptr;

void DifferenceMode::setActive(bool active) {
    // Writes the report, a new one is made the next time
    if (!active)
        report.reset();

    if (!enterEffectHook || enterEffectHook->isEnabled() == active)
        return;

    auto result = active ? enterEffectHook->enable() : enterEffectHook->disable();
    if (!result)
        log::warn("Couldn't change the hook for the enter effects: {}", result.unwrapErr());
}

#include <Geode/modify/PlayLayer.hpp>
class $modify(DifferenceModePlayLayer, PlayLayer) {
    static void onModify(auto& self) {
        // The game calls this for every object on the screen, so it's only there when it's needed
        if (auto result = self.getHook("PlayLayer::applyEnterEffect")) {
            enterEffectHook = result.unwrap();
            enterEffectHook->setAutoEnable(false);
        }
    }

    // One of the enter effects moves objects in a random direction, both of us have to take the same one
    void applyEnterEffect(GameObject* object, int enterType, bool isRight) {
        auto renderer = Renderer::get(this);
        auto& current = isRight ? object->m_enterType : object->m_exitType;

        if (renderer && enterType == -ENTER_CHAOTIC && current == -1 && !object->m_ignoreEnter) {
            float distance = isRight
                ? m_gameState.m_cameraLastPosition.x + m_cameraWidth - m_enterEffectPosition.x
                : m_enterEffectPosition.x - m_gameState.m_cameraLastPosition.x;

            auto instance = renderer->getSpriteStore().getInstance(object);
            if (instance && distance < ENTER_EDGE) {
                current = enterType;
                object->m_unk3D8 = CHAOTIC_ENTER_ANGLE(getChaoticEnterStep(*instance, renderer->getNextFrame()));
            }
        }

        PlayLayer::applyEnterEffect(object, enterType, isRight);
    }
};

#include <Geode/modify/CCDirector.hpp>
class $modify(DifferenceModeCCDirector, CCDirector) {
    void drawScene() {
        if (!getActiveMode())
            return CCDirector::drawScene();

        calculateDeltaTime();
        if (!m_bPaused)
            m_pScheduler->update(m_fDeltaTime);
        if (m_pNextScene)
            setNextScene();
        m_uTotalFrames++;

        // The level could have been closed just now, the next frame will be a normal one
        auto differenceMode = getActiveMode();
        if (!differenceMode)
            return;

        auto oldDT = m_fDeltaTime;
        m_fDeltaTime = 0.0f;
        differenceMode->drawSceneHook();
        m_fDeltaTime = oldDT;
    }
};
