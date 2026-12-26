#include "renderer/Renderer.hpp"

#include <Geode/binding/FMODAudioEngine.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/GJGameLoadingLayer.hpp>
#include <Geode/binding/LocalLevelManager.hpp>

using namespace geode::prelude;

// Size of the other round buttons in case they can't be found
#define DEFAULT_BUTTON_SIZE 25.0f

// Where the checkboxes are compared to the center of the popup
#define CHECKBOX_X -62.0f
// Space between a checkbox and the text next to it
#define CHECKBOX_GAP 8.0f

static bool isReloadingLevel = false;

static bool hasLevelString(GJGameLevel* level) {
    if (level->m_levelString.empty() && level->m_levelType == GJLevelType::Main)
        level->m_levelString = LocalLevelManager::get()->getMainLevelString(level->m_levelID);
    return !level->m_levelString.empty();
}

/*
    The game goes through this at the very end of leaving a level. Instead
    of opening the level page, this opens the loading screen that is
    normally used between a level and the editor. It waits for the
    current level to be gone before loading the next one.
*/
#include <Geode/modify/GameManager.hpp>
class $modify(ReloadGameManager, GameManager) {
    void returnToLastScene(GJGameLevel* level) {
        auto layer = PlayLayer::get();
        if (!isReloadingLevel || !layer || !hasLevelString(level))
            return GameManager::returnToLastScene(level);

        auto loadingLayer = GJGameLoadingLayer::transitionToLoadingLayer(level, false);

        CC_SAFE_RETAIN(loadingLayer);
        CC_SAFE_RELEASE(layer->m_loadingLayer);
        layer->m_loadingLayer = loadingLayer;
    }
};

struct BismuthOptions {
    bool isEnabled;
    bool hasDebugTools;

    bool operator==(const BismuthOptions&) const = default;
};

static BismuthOptions getOptions() {
    return {
        .isEnabled     = Mod::get()->getSettingValue<bool>("enabled"),
        .hasDebugTools = Mod::get()->getSettingValue<bool>("debug_tools")
    };
}

class BismuthPopup : public Popup {
public:
    static BismuthPopup* create(const BismuthOptions& options, const char* note, Function<void(BismuthOptions)> changed) {
        auto ret = new BismuthPopup;
        if (ret->init(options, note, std::move(changed))) {
            ret->autorelease();
            return ret;
        }

        delete ret;
        return nullptr;
    }

private:
    bool init(const BismuthOptions& options, const char* note, Function<void(BismuthOptions)> changed) {
        if (!Popup::init(230.0f, 155.0f))
            return false;

        this->options = options;
        this->changed = std::move(changed);

        setID("popup"_spr);
        setTitle("Bismuth");

        enabledCheckbox = addCheckbox("enabled", "Enabled", options.isEnabled, 25.0f);
        debugCheckbox   = addCheckbox("debug-tools", "Debug tools", options.hasDebugTools, -1.0f);

        auto noteLabel = CCLabelBMFont::create(note, "chatFont.fnt");
        noteLabel->setID("restart-note");
        noteLabel->setScale(0.6f);
        m_mainLayer->addChildAtPosition(noteLabel, Anchor::Center, { 0.0f, -23.0f });

        auto button = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("OK"), this, menu_selector(BismuthPopup::onConfirm)
        );
        button->setID("ok-button");
        m_buttonMenu->addChildAtPosition(button, Anchor::Bottom, { 0.0f, 25.0f });

        return true;
    }

    CCMenuItemToggler* addCheckbox(const std::string& id, const char* text, bool isOn, float y) {
        auto checkbox = CCMenuItemExt::createTogglerWithStandardSprites(0.7f, [](CCMenuItemToggler*) {});
        checkbox->setID(id + "-checkbox");
        checkbox->toggle(isOn);

        auto label = CCLabelBMFont::create(text, "bigFont.fnt");
        label->setID(id + "-label");
        label->setScale(0.5f);
        label->setAnchorPoint({ 0.0f, 0.5f });

        float textStart = CHECKBOX_X + checkbox->getScaledContentWidth() * 0.5f + CHECKBOX_GAP;
        m_buttonMenu->addChildAtPosition(checkbox, Anchor::Center, { CHECKBOX_X, y });
        m_mainLayer->addChildAtPosition(label, Anchor::Center, { textStart, y + 1.0f });

        return checkbox;
    }

    void onConfirm(CCObject*) {
        BismuthOptions selected = {
            .isEnabled     = enabledCheckbox->isToggled(),
            .hasDebugTools = debugCheckbox->isToggled()
        };

        // The popup could be gone after closing it
        bool hasChanged = selected != options;
        auto callback = std::move(changed);

        onClose(nullptr);

        if (hasChanged)
            callback(selected);
    }

private:
    BismuthOptions options {};
    CCMenuItemToggler* enabledCheckbox = nullptr;
    CCMenuItemToggler* debugCheckbox   = nullptr;
    Function<void(BismuthOptions)> changed;
};

#include <Geode/modify/PauseLayer.hpp>
class $modify(RendererPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        // The menus are inside of the main layer
        auto menu = getChildByIDRecursive("right-button-menu");
        if (!menu)
            return;

        float size = DEFAULT_BUTTON_SIZE;
        if (auto options = menu->getChildByID("options-button"))
            size = options->getScaledContentWidth();

        auto sprite = CircleButtonSprite::createWithSprite(
            "pause-icon.png"_spr, 1.0f, CircleBaseColor::Green, CircleBaseSize::Small
        );
        sprite->setScale(size / sprite->getContentWidth());

        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(RendererPauseLayer::onBismuth)
        );
        button->setID("options-button"_spr);

        menu->addChild(button);
        menu->updateLayout();
    }

    void reloadLevel() {
        isReloadingLevel = true;
        onQuit(nullptr);
        isReloadingLevel = false;

        // Leaving a level starts the menu music
        FMODAudioEngine::get()->stopAllMusic(true);
    }

    void changeOptions(const BismuthOptions& options) {
        auto renderer = Renderer::get();

        Mod::get()->setSettingValue("enabled", options.isEnabled);
        Mod::get()->setSettingValue("debug_tools", options.hasDebugTools);

        // The debug tools don't do anything without the renderer
        if (!renderer && !options.isEnabled)
            return;

        // The game only has all of its objects while the debug tools are on
        if (renderer && renderer->isDebugToolsEnabled() && options.hasDebugTools)
            renderer->setEnabled(options.isEnabled);
        else
            reloadLevel();
    }

    void onBismuth(CCObject*) {
        auto renderer = Renderer::get();
        bool canSwitch = renderer && renderer->isDebugToolsEnabled();

        auto popup = BismuthPopup::create(
            getOptions(),
            canSwitch ? "Changing the debug tools restarts the level" : "Changing these restarts the level",
            [self = Ref(this)](BismuthOptions options) { self->changeOptions(options); }
        );

        if (popup)
            popup->show();
    }
};
