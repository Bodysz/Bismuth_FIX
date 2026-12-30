#include "ObjectCreation.hpp"
#include "common.hpp"
#include "utils/StepTime.hpp"

#include <Geode/modify/EditLevelLayer.hpp>
#include <Geode/modify/GameManager.hpp>
#include <Geode/modify/GameObject.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <atomic>
#include <charconv>
#include <thread>
#include <typeindex>

using namespace geode::prelude;

/*
    Most of the time a level needs to load is spent on creating its objects. Nearly all of them only
    depend on their own part of the level's text, so while the page of a level is open they get
    created in advance, a few of them every frame. The game still loads the level by itself, and
    gets a finished object every time it asks for one that's ready.
*/

// In nanoseconds, pages can need more time than usual on slower computers
#define MAX_STEP_TIME 8000000ull

// A level can need a few hundred megabytes
#define MIN_FREE_MEMORY (3ull << 29)

#define OBJECT_ID_KEY     1
#define GROUP_PARENTS_KEY 274

#define PROPERTY_COUNT 606

#define SECRET_COIN_ID 142
#define USER_COIN_ID   1329
#define TEXT_OBJECT_ID 914
#define START_POS_ID   31

// These need the level they are in
static constexpr std::array LEVEL_OBJECT_IDS = {
    START_POS_ID, SECRET_COIN_ID, TEXT_OBJECT_ID, USER_COIN_ID
};

// What the game goes through to create one of the prepared objects
static constexpr std::array<u32, 44> CREATION_FUNCTIONS = {
    0x29a210, // GameObject::objectFromVector
    0x288930, // GameObject::createWithKey
    0x28ada0, // GameObject::createWithFrame
    0x28ae30, // GameObject::initWithTexture
    0x28ae70, // GameObject::commonSetup
    0x28e020, // GameObject::customSetup
    0x293ef0, // GameObject::commonInteractiveSetup
    0x2acb40, // GameObject::setupCustomSprites
    0x28b9d0, // GameObject::addColorSprite
    0x28b0d0, // GameObject::addGlow
    0x28b880, // GameObject::addEmptyGlow
    0x28b8f0, // GameObject::createGlow
    0x294420, // GameObject::addCustomChild
    0x2944e0, // GameObject::addCustomColorChild
    0x299b20, // GameObject::loadGroupsFromString
    0x2997d0, // GameObject::addToGroup
    0x29d830, // GameObject::saveActiveColors
    0x29d9e0, // GameObject::setObjectColor
    0x28d700, // GameObject::setStartPos
    0x294d10, // GameObject::setPosition
    0x294fc0, // GameObject::setRotation
    0x295120, // GameObject::setRotationX
    0x295270, // GameObject::setRotationY
    0x295390, // GameObject::setFlipX
    0x2953d0, // GameObject::setFlipY
    0x295600, // GameObject::setScale
    0x2a1720, // EnhancedGameObject::init
    0x2a1f80, // EnhancedGameObject::customSetup
    0x2a1be0, // EnhancedGameObject::customObjectSetup
    0x2a1b70, // EnhancedGameObject::saveActiveColors
    0x647650, // EffectGameObject::init
    0x64a320, // EffectGameObject::customSetup
    0x64a610, // EffectGameObject::customObjectSetup
    0x6567e0, // KeyframeGameObject::init
    0x656b80, // KeyframeGameObject::customObjectSetup
    0x6528f0, // KeyframeAnimTriggerObject::init
    0x652ce0, // KeyframeAnimTriggerObject::customObjectSetup
    0x653230, // EnhancedTriggerObject::customObjectSetup
    0x65a0d0, // SpawnTriggerGameObject::init
    0x65a5e0, // SpawnTriggerGameObject::customObjectSetup
    0x639e40, // EnterEffectObject::customSetup
    0x639fa0, // EnterEffectObject::customObjectSetup
    0x65f6b0, // CameraTriggerGameObject::customObjectSetup
    0x65d150  // TransformTriggerGameObject::customObjectSetup
};

// They only use these for the editor, or for start positions
static constexpr std::array<std::string_view, 3> EDITOR_MODS = {
    "alphalaneous.tinker", "blueblock6.cleanstartpos", "bodszn.be-utils"
};

// Every object gets the next number when it's created
static i32& getNextUniqueID() {
    return *(i32*)(base::get() + 0x8fe470);
}

// Every node gets the next number when it's added to another one. Sprites with the same z order are drawn in this order.
static u32& getNextArrival() {
    return *(u32*)(base::getCocos() + 0x1ab000);
}

static bool isCreationChanged() {
    static const auto addresses = [] {
        std::unordered_set<uintptr_t> result;
        for (u32 offset : CREATION_FUNCTIONS)
            result.insert(base::get() + offset);
        return result;
    }();

    for (auto mod : Loader::get()->getAllMods()) {
        if (!mod->isLoaded() || mod == Mod::get())
            continue;

        if (std::ranges::find(EDITOR_MODS, std::string_view(mod->getID())) != EDITOR_MODS.end())
            continue;

        for (auto hook : mod->getHooks()) {
            if (hook->isEnabled() && addresses.contains(hook->getAddress()))
                return true;
        }
    }

    return false;
}

static bool hasEnoughMemory() {
    MEMORYSTATUSEX status = { sizeof(status) };
    return GlobalMemoryStatusEx(&status)
        && status.ullAvailPhys     > MIN_FREE_MEMORY
        && status.ullAvailPageFile > MIN_FREE_MEMORY;
}

// The text of a level, split into its objects. The first part has the settings of the level.
struct LevelText {
    std::string text;
    std::vector<std::string> parts;
    std::atomic<bool> isReady = false;

    static std::shared_ptr<LevelText> read(std::string levelString) {
        auto result = std::make_shared<LevelText>();

        std::thread([result, levelString = std::move(levelString)] {
            result->text = ZipUtils::decompressString(levelString, false, 0);
            result->split();
            result->isReady = true;
        }).detach();

        return result;
    }

private:
    void split() {
        parts.reserve(std::ranges::count(text, ';') + 1);

        for (usize start = 0; start < text.size();) {
            usize end = std::min(text.find(';', start), text.size());
            parts.emplace_back(text, start, end - start);
            start = end + 1;
        }
    }
};

struct PreparedObject {
    // Nothing if the game leaves the object out, for example in low detail mode
    GameObject* object = nullptr;

    bool isReady = false;
    u8   idCount = 0;
    u16  arrivalCount = 0;
};

class ObjectPreloader {
public:
    // Called every frame while the page of a level is open
    void update(GJGameLevel* level) {
        bool isPlaying = PlayLayer::get() != nullptr;
        if ((isPlaying && receiver) || !Mod::get()->getSettingValue<bool>("fast_loading"))
            return;

        // The level was left before all of its objects were there
        if (receiver) {
            receiver = nullptr;
            clear();
        }

        if (!isSameLevel(level))
            start(level);

        // The text can already be read while the last level is still fading out
        if (isStopped || isPlaying || !text->isReady)
            return;

        if (isCreationChanged() || !hasEnoughMemory()) {
            log::debug("Stopped creating objects in advance after {} of them", nextIndex);
            clear();
            isStopped = true;
            return;
        }

        createObjects();
    }

    void clear() {
        // The page closes while the level is still taking its objects
        if (receiver)
            return;

        for (auto& prepared : objects) {
            if (prepared.object)
                unusedObjects.push_back(prepared.object);
        }

        objects.clear();
        text.reset();
        levelString = nullptr;
        nextIndex   = 0;
        isStopped   = false;

        if (!unusedObjects.empty() && !isReleasing) {
            isReleasing = true;
            releaseUnused();
        }
    }

    void clearNow() {
        receiver = nullptr;
        clear();

        for (auto object : unusedObjects)
            object->release();

        unusedObjects.clear();
    }

    // Whether the level that's about to be loaded is the one from the page
    bool isReadyFor(GJGameLevel* level, const std::string& levelText) {
        return !objects.empty()
            && !receiver
            && Mod::get()->getSettingValue<bool>("fast_loading")
            && isLowDetail == level->m_lowDetailModeToggled
            && hasGlow     == GameManager::get()->m_addGlow
            && levelText   == text->text
            && !isCreationChanged()
            && updateObjectWatchers()
            && !areObjectsChangedByPack();
    }

    const std::string& getSettings() {
        return text->parts[0];
    }

    void giveTo(PlayLayer* layer) {
        // The game doesn't have to read anything for the objects that are already there
        usize readyCount = 0;
        for (usize i = 1; i < objects.size(); i++) {
            if (objects[i].isReady) {
                text->parts[i].clear();
                readyCount++;
            }
        }

        log::debug("{} of {} objects were created in advance", readyCount, objects.size() - 1);

        // It has already taken the settings
        text->parts[0] = std::move(layer->m_objectStrings[0]);
        layer->m_objectStrings.swap(text->parts);
        receiver = layer;
    }

    void beginStep(PlayLayer* layer) {
        if (layer == receiver)
            nextIndex = layer->m_objectsCreated;
    }

    void endStep(PlayLayer* layer) {
        if (layer == receiver && layer->m_loadingProgress >= 1.0f) {
            receiver = nullptr;
            clear();
        }
    }

    // Returns false if the game has to create the next object
    bool takeNext(GJBaseGameLayer* layer, GameObject*& result) {
        if (!receiver || layer != receiver || nextIndex >= objects.size())
            return false;

        auto& prepared = objects[nextIndex++];
        if (!prepared.isReady)
            return false;

        result = prepared.object;
        if (result)
            addToLevel(prepared);

        prepared = {};
        return true;
    }

    bool isCreatingObjects() const {
        return isCreating;
    }

    void setNeedsLevel() {
        needsLevel = true;
    }

    // Objects look for their colors when they're created, but the ones of the level aren't there yet
    GJEffectManager* getTemporaryColors() {
        if (!temporaryColors) {
            temporaryColors = GJEffectManager::create();
            temporaryColors->retain();
        }

        return temporaryColors;
    }

private:
    GJGameLevel* level = nullptr;

    // Only to notice when the level gets downloaded again
    const char* levelString = nullptr;
    usize levelStringSize = 0;

    bool isLowDetail = false;
    bool hasGlow     = false;
    bool isStopped   = false;

    std::shared_ptr<LevelText> text;
    std::vector<PreparedObject> objects;
    usize nextIndex = 0;

    PlayLayer* receiver = nullptr;

    bool isCreating = false;
    bool needsLevel = false;
    // Stays around until the game closes
    GJEffectManager* temporaryColors = nullptr;
    std::unordered_set<i32> levelObjectIds { LEVEL_OBJECT_IDS.begin(), LEVEL_OBJECT_IDS.end() };

    std::vector<std::string> values = std::vector<std::string>(PROPERTY_COUNT);
    std::vector<void*> isPresent = std::vector<void*>(PROPERTY_COUNT);

    std::vector<GameObject*> unusedObjects;
    bool isReleasing = false;

    bool isSameLevel(GJGameLevel* other) {
        return level == other
            && levelString     == other->m_levelString.data()
            && levelStringSize == other->m_levelString.size()
            && isLowDetail     == other->m_lowDetailModeToggled
            && hasGlow         == GameManager::get()->m_addGlow;
    }

    void start(GJGameLevel* newLevel) {
        clear();

        level           = newLevel;
        levelString     = level->m_levelString.data();
        levelStringSize = level->m_levelString.size();
        isLowDetail     = level->m_lowDetailModeToggled;
        hasGlow         = GameManager::get()->m_addGlow;

        isStopped = levelStringSize == 0 || !updateObjectWatchers() || areObjectsChangedByPack();
        if (!isStopped)
            text = LevelText::read(level->m_levelString);
    }

    void createObjects() {
        if (objects.empty()) {
            objects.resize(text->parts.size());
            nextIndex = 1;
        }

        if (nextIndex >= objects.size())
            return;

        // It stays on after the editor has been closed
        auto manager = GameManager::get();
        bool wasEditorEnabled = std::exchange(manager->m_editorEnabled, false);

        ObjectCreationScope scope;
        isCreating = true;

        for (u64 end = getTime() + std::min<u64>(getStepTime(), MAX_STEP_TIME); nextIndex < objects.size() && getTime() < end; nextIndex++)
            objects[nextIndex] = createObject(text->parts[nextIndex]);

        isCreating = false;
        manager->m_editorEnabled = wasEditorEnabled;
    }

    PreparedObject createObject(const std::string& string) {
        readValues(string);

        i32 id = isPresent[OBJECT_ID_KEY] ? std::atoi(values[OBJECT_ID_KEY].c_str()) : 0;
        if (levelObjectIds.contains(id) || isPresent[GROUP_PARENTS_KEY])
            return {};

        // The level should not be able to tell that some of the numbers have already been given out
        i32  firstId = getNextUniqueID();
        u32  arrival = std::exchange(getNextArrival(), 1);

        needsLevel = false;
        auto object = GameObject::objectFromVector(values, isPresent, nullptr, isLowDetail);

        i32 idCount      = std::exchange(getNextUniqueID(), firstId) - firstId;
        u32 arrivalCount = std::exchange(getNextArrival(),  arrival) - 1;

        if (object && (needsLevel || !isSimpleObject(object))) {
            levelObjectIds.insert(id);
            return {};
        }

        if (object) {
            object->m_uniqueID -= firstId;
            object->retain();
        }

        return { object, true, (u8)idCount, (u16)arrivalCount };
    }

    // Other classes could need the level in their setup
    static bool isSimpleObject(GameObject* object) {
        static const std::unordered_set<std::type_index> types = {
            typeid(GameObject),
            typeid(EnhancedGameObject),
            typeid(EffectGameObject),
            typeid(KeyframeGameObject),
            typeid(KeyframeAnimTriggerObject),
            typeid(EnhancedTriggerObject),
            typeid(SpawnTriggerGameObject),
            typeid(EnterEffectObject),
            typeid(CameraTriggerGameObject),
            typeid(TransformTriggerGameObject)
        };

        return types.contains(typeid(*object));
    }

    void readValues(const std::string& string) {
        std::ranges::fill(isPresent, nullptr);

        i32 key = 0;
        bool isKey = true;

        for (usize start = 0; start < string.size(); isKey = !isKey) {
            usize end = std::min(string.find(',', start), string.size());

            if (isKey) {
                key = 0;
                std::from_chars(string.data() + start, string.data() + end, key);
            } else if (key > 0 && key < PROPERTY_COUNT) {
                values[key].assign(string, start, end - start);
                isPresent[key] = this;
            }

            start = end + 1;
        }
    }

    static void moveArrivals(GameObject* object, CCNode* node, u32 offset) {
        if (!node)
            return;

        // Zero means that it has never been added to anything
        if (u32 arrival = node->getOrderOfArrival())
            node->setOrderOfArrival(arrival + offset);

        for (auto child : CCArrayExt<CCNode*, false>(node->getChildren())) {
            if (child != object->m_colorSprite && child != object->m_glowSprite)
                moveArrivals(object, child, offset);
        }
    }

    // The part of the setup that uses the level
    void addToLevel(const PreparedObject& prepared) {
        auto object = prepared.object;

        i32& nextId = getNextUniqueID();
        object->m_uniqueID += nextId;
        object->m_unknown5  = object->m_uniqueID;

        for (i32 i = 0; i < prepared.idCount; i++)
            receiver->m_unk3680[nextId++] = object;

        if (prepared.arrivalCount > 0) {
            u32& nextArrival = getNextArrival();
            moveArrivals(object, object, nextArrival - 1);
            moveArrivals(object, object->m_colorSprite, nextArrival - 1);
            moveArrivals(object, object->m_glowSprite,  nextArrival - 1);
            nextArrival += prepared.arrivalCount;
        }

        auto colors = receiver->m_effectManager;
        object->m_goEffectManager    = colors;
        object->m_mainActionSprite   = colors->getColorSprite(object->m_activeMainColorID);
        object->m_detailActionSprite = colors->getColorSprite(object->m_activeDetailColorID);

        // The same as autorelease, without showing it to other mods again
        CCPoolManager::sharedPoolManager()->addObject(object);
    }

    // Deleting all of them at once would be noticeable
    void releaseUnused() {
        for (u64 end = getTime() + std::min<u64>(getStepTime(), MAX_STEP_TIME); !unusedObjects.empty() && getTime() < end;) {
            unusedObjects.back()->release();
            unusedObjects.pop_back();
        }

        isReleasing = !unusedObjects.empty();
        if (isReleasing)
            Loader::get()->queueInMainThread([this] { releaseUnused(); });
    }
};

static ObjectPreloader preloader;

class $modify(PreloadingGameObject, GameObject) {
    static GameObject* objectFromVector(
        std::vector<std::string>& values, std::vector<void*>& isPresent, GJBaseGameLayer* layer, bool isLowDetail
    ) {
        GameObject* object = nullptr;
        if (preloader.takeNext(layer, object))
            return object;

        return GameObject::objectFromVector(values, isPresent, layer, isLowDetail);
    }

    void saveActiveColors() {
        if (!preloader.isCreatingObjects())
            return GameObject::saveActiveColors();

        m_goEffectManager = preloader.getTemporaryColors();

        // New colors get a number too, but the ones of the level will do that by themselves
        u32 arrival = getNextArrival();
        GameObject::saveActiveColors();
        getNextArrival() = arrival;
    }

    CCParticleSystemQuad* createAndAddParticle(int type, const char* name, int tag, tCCPositionType positionType) {
        if (preloader.isCreatingObjects())
            preloader.setNeedsLevel();

        return GameObject::createAndAddParticle(type, name, tag, positionType);
    }
};

class $modify(PreloadingPlayLayer, PlayLayer) {
    static void onModify(auto& self) {
        // Other mods should see the whole text of the level
        (void)self.setHookPriority("PlayLayer::prepareCreateObjectsFromSetup", Priority::Last);
        (void)self.setHookPriority("PlayLayer::processCreateObjectsFromSetup", Priority::Last);
    }

    void prepareCreateObjectsFromSetup(std::string& levelText) {
        if (!preloader.isReadyFor(m_level, levelText)) {
            preloader.clearNow();
            return PlayLayer::prepareCreateObjectsFromSetup(levelText);
        }

        levelText = preloader.getSettings() + ";";
        PlayLayer::prepareCreateObjectsFromSetup(levelText);
        preloader.giveTo(this);
    }

    void processCreateObjectsFromSetup() {
        preloader.beginStep(this);
        PlayLayer::processCreateObjectsFromSetup();
        preloader.endStep(this);
    }
};

class $modify(PreloadingGameManager, GameManager) {
    // Every texture gets replaced
    void reloadAll(bool switchingModes, bool toFullscreen, bool borderless, bool fix, bool unused) {
        preloader.clearNow();
        GameManager::reloadAll(switchingModes, toFullscreen, borderless, fix, unused);
    }
};

// Stays on the page of a level
class PreloadingNode : public CCNode {
public:
    static void addTo(CCNode* page, GJGameLevel*& level) {
        auto node = new PreloadingNode(level);
        node->init();
        node->autorelease();
        node->setID("object-preloader"_spr);
        node->scheduleUpdate();
        page->addChild(node);
    }

    void update(float) override {
        if (isOpen())
            preloader.update(level);
    }

    void onExit() override {
        CCNode::onExit();
        preloader.clear();
    }

private:
    // The page can replace it once it has been downloaded
    GJGameLevel*& level;

    // Returns false while something else is taking the place of the page
    bool isOpen() {
        auto scene = CCScene::get();
        if (auto transition = typeinfo_cast<CCTransitionScene*>(scene))
            scene = transition->m_pInScene;

        CCNode* root = this;
        while (root->getParent())
            root = root->getParent();

        return root == scene;
    }

    explicit PreloadingNode(GJGameLevel*& level) : level(level) {}
};

class $modify(PreloadingLevelInfoLayer, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool isChallenge) {
        if (!LevelInfoLayer::init(level, isChallenge))
            return false;

        PreloadingNode::addTo(this, m_level);
        return true;
    }
};

class $modify(PreloadingEditLevelLayer, EditLevelLayer) {
    bool init(GJGameLevel* level) {
        if (!EditLevelLayer::init(level))
            return false;

        PreloadingNode::addTo(this, m_level);
        return true;
    }
};
