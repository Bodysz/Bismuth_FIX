#include "OverdrawView.hpp"
#include "Renderer.hpp"

using namespace geode::prelude;

$on_mod(Loaded) {
    // The loading screen has to be there first
    queueInMainThread([] {
        if (Mod::get()->getSettingValue<bool>("enabled") && isOpenGLAtLeastVersion(4, 3))
            RendererShaders::get().compileInBackground();
    });
}

static bool isLevelStarting = false;
static bool isLevelEnding = false;

#include <Geode/modify/PlayLayer.hpp>
class $modify(RendererPlayLayer, PlayLayer) {
    struct Fields {
        CCNode* container = nullptr;
    };

    static void onModify(auto& self) {
        if (auto result = self.setHookPriorityPre("PlayLayer::setupHasCompleted", Priority::First); !result)
            log::warn("Unable to change the order of the hooks: {}", result.unwrapErr());
    }

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects))
            return false;

        auto view = OverdrawView::create();
        if (view) {
            m_objectLayer->addChild(view->getPreDrawNode(), -10000);
            m_objectLayer->addChild(view, 10000);
            addChild(view->getText(), 10000);
        }

        return true;
    }

    void setupHasCompleted() {
        // Node IDs finds the progress bar and the labels by looking at what has been added while
        // the game does this. There can't be anything else, so everything goes in here instead.
        auto container = CCNode::create();
        container->setID("container"_spr);
        addChild(container, 1000);
        m_fields->container = container;

        isLevelStarting = true;
        PlayLayer::setupHasCompleted();
        isLevelStarting = false;
    }

    void resetLevel() {
        // The first time, this gets called from PlayLayer::setupHasCompleted().
        // All the objects are ready at this point.
        if (isLevelStarting) {
            isLevelStarting = false;

            if (auto renderer = Renderer::create(this))
                m_fields->container->addChild(renderer);
        }

        auto renderer = Renderer::get(this);
        if (!renderer)
            return PlayLayer::resetLevel();

        renderer->reset();
        renderer->restartLevel([&] { PlayLayer::resetLevel(); });
    }

    void updateVisibility(float dt) {
        auto renderer = Renderer::get(this);
        if (renderer)
            renderer->update(dt);

        PlayLayer::updateVisibility(dt);

        if (renderer)
            renderer->stopObjectPulse();
    }

    void postUpdate(float dt) {
        isLevelEnding = true;
        PlayLayer::postUpdate(dt);
        isLevelEnding = false;
    }

    void onQuit() {
        // In this case, the game hides all of its batch nodes
        if (isLevelEnding) {
            if (auto renderer = Renderer::get(this))
                renderer->hideBatchNodes();
        }

        PlayLayer::onQuit();
    }

    CheckpointObject* createCheckpoint() {
        auto checkpoint = PlayLayer::createCheckpoint();

        auto renderer = Renderer::get(this);
        if (renderer && checkpoint)
            renderer->getGroupManager().storeCheckpoint(checkpoint);

        return checkpoint;
    }

    void loadFromCheckpoint(CheckpointObject* checkpoint) {
        PlayLayer::loadFromCheckpoint(checkpoint);

        if (auto renderer = Renderer::get(this)) {
            renderer->getGroupManager().restoreCheckpoint(checkpoint, m_effectManager);
            renderer->getAreaEffects().reset();
        }
    }
};

#include <Geode/modify/CheckpointObject.hpp>
class $modify(RendererCheckpointObject, CheckpointObject) {
    struct Fields {
        CheckpointObject* checkpoint = nullptr;

        ~Fields() {
            if (auto renderer = Renderer::get())
                renderer->getGroupManager().removeCheckpoint(checkpoint);
        }
    };

    bool init() {
        if (!CheckpointObject::init())
            return false;

        m_fields->checkpoint = this;
        return true;
    }
};

#include <Geode/modify/GJBaseGameLayer.hpp>
class $modify(RendererGJBaseGameLayer, GJBaseGameLayer) {
    void preUpdateVisibility(float dt) {
        GJBaseGameLayer::preUpdateVisibility(dt);

        if (auto renderer = Renderer::get(this))
            renderer->filterActiveObjects();
    }

    void processMoveActions() {
        GJBaseGameLayer::processMoveActions();

        if (auto renderer = Renderer::get(this))
            renderer->getTriggerTracker().applyMoveActions();
    }

    void processFollowActions() {
        GJBaseGameLayer::processFollowActions();

        if (auto renderer = Renderer::get(this))
            renderer->getTriggerTracker().applyFollowActions();
    }

    void processRotationActions() {
        auto renderer = Renderer::get(this);
        if (!renderer)
            return GJBaseGameLayer::processRotationActions();

        renderer->getTriggerTracker().beginRotations();
        GJBaseGameLayer::processRotationActions();
        renderer->getTriggerTracker().endRotations();
    }

    void processTransformActions(bool visibleFrame) {
        auto renderer = Renderer::get(this);
        if (!renderer)
            return GJBaseGameLayer::processTransformActions(visibleFrame);

        renderer->getTriggerTracker().beginTransforms();
        GJBaseGameLayer::processTransformActions(visibleFrame);
        renderer->getTriggerTracker().endTransforms();
    }

    void processAreaEffects(
        std::vector<EnterEffectInstance>* effects,
        GJAreaActionType type,
        float dt,
        bool visibleFrame
    ) {
        auto renderer = Renderer::get(this);
        if (!renderer)
            return GJBaseGameLayer::processAreaEffects(effects, type, dt, visibleFrame);

        renderer->getAreaEffects().beginUpdate(type);
        GJBaseGameLayer::processAreaEffects(effects, type, dt, visibleFrame);
        renderer->getAreaEffects().endUpdate();
    }

    void claimRotationAction(
        int targetId,
        int centerId,
        float& rotation,
        float& offset,
        bool ignoreStaticGroups,
        bool unused
    ) {
        GJBaseGameLayer::claimRotationAction(targetId, centerId, rotation, offset, ignoreStaticGroups, unused);

        if (auto renderer = Renderer::get(this))
            renderer->getTriggerTracker().onClaimRotation(targetId, centerId, rotation, offset);
    }

    CCPoint claimMoveAction(int groupId, bool ignoreStaticGroups) {
        auto move = GJBaseGameLayer::claimMoveAction(groupId, ignoreStaticGroups);

        if (auto renderer = Renderer::get(this))
            renderer->getTriggerTracker().onClaimMove(groupId, move);

        return move;
    }

    // Silent move triggers move their target right away
    void triggerMoveCommand(EffectGameObject* object) {
        auto renderer = Renderer::get(this);
        auto group    = renderer && object->m_isSilent ? getGroup(object->m_targetGroupID) : nullptr;

        if (!group)
            return GJBaseGameLayer::triggerMoveCommand(object);

        // All the objects are moved by the same amount, except for the ones that always keep their x position
        GameObject* target = nullptr;
        for (auto member : CCArrayExt<GameObject*, false>(group)) {
            if (!member->m_tempOffsetXRelated) {
                target = member;
                break;
            }
        }

        if (!target)
            return GJBaseGameLayer::triggerMoveCommand(object);

        glm::dvec2 previous = { target->m_positionX, target->m_positionY };

        GJBaseGameLayer::triggerMoveCommand(object);

        renderer->getGroupManager().moveGroup(
            object->m_targetGroupID,
            target->m_positionX - previous.x,
            target->m_positionY - previous.y
        );
    }
};

#include <Geode/modify/EnterEffectInstance.hpp>
class $modify(RendererEnterEffectInstance, EnterEffectInstance) {
    void updateTransitions(float dt, GJBaseGameLayer* layer) {
        EnterEffectInstance::updateTransitions(dt, layer);

        if (auto renderer = Renderer::get(layer))
            renderer->getAreaEffects().onUpdate(this);
    }
};

#include <Geode/modify/EnhancedGameObject.hpp>
class $modify(RendererEnhancedGameObject, EnhancedGameObject) {
    void updateRotateAction(float dt) {
        // Keep the rotation of everything in sync so that both renderers can be compared
        auto renderer = Renderer::get();
        if (renderer && renderer->isDebugToolsEnabled()) {
            m_rotationAnimationSpeed = renderer->getGameTimer();
            dt = 0.0f;
        }

        EnhancedGameObject::updateRotateAction(dt);
    }
};

static void showLoadAlerts() {
    if (!isOpenGLAtLeastVersion(4, 3)) {
        std::string version = (const char*)glGetString(GL_VERSION);
        std::transform(version.begin(), version.end(), version.begin(), [](char ch) { return std::tolower(ch); });

        if (version.find("reviangle") != std::string::npos) {
            FLAlertLayer::create(
                "Bismuth error!",
                "You are using ReviANGLE which does not supply the required OpenGL version 4.3\n"
                "Disable ReviANGLE and try again.",
                "Ok"
            )->show();
            return;
        }

        FLAlertLayer::create(
            "Bismuth error!",
            "Your GPU does not support the required OpenGL 4.3!\n"
            "Make sure your GPU drivers are updated.",
            "Ok"
        )->show();
        return;
    }

    if (isIntelGPU()) {
        FLAlertLayer::create(
            "Bismuth warning!",
            "Bismuth is unstable and likely very slow on Intel integrated GPUs!\n",
            "Ok"
        )->show();
    }
}

#include <Geode/modify/MenuLayer.hpp>
class $modify(RendererMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init())
            return false;

        static bool hasShownAlerts = false;
        if (!hasShownAlerts) {
            hasShownAlerts = true;
            queueInMainThread([] { showLoadAlerts(); });
        }

        return true;
    }
};

#include <Geode/modify/LevelEditorLayer.hpp>
class $modify(RendererLevelEditorLayer, LevelEditorLayer) {
    bool init(GJGameLevel* level, bool noUI) {
        if (!LevelEditorLayer::init(level, noUI))
            return false;

        auto view = OverdrawView::create();
        if (view) {
            m_objectLayer->addChild(view->getPreDrawNode(), -10000);
            m_objectLayer->addChild(view, 10000);

            m_editorUI->addChild(view->getText(), 10000);
            view->getText()->setPosition({ 44, 116 });
        }

        return true;
    }
};
