#include "ObjectCreation.hpp"
#include "common.hpp"

#include <Geode/modify/CCObject.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <filesystem>

using namespace geode::prelude;

/*
    Some mods look at everything that gets created, to change the classes a texture pack or
    another mod asks for. A level creates hundreds of thousands of objects, and looking at them
    takes longer than creating them. When nobody asks for any of them, they don't have to be seen.
*/

#define CLASS_LISTENER_ID "alphalaneous.alphas_geode_utils"

// These only look for the names of classes
static constexpr std::array<std::string_view, 2> CLASS_NAME_MODS = {
    CLASS_LISTENER_ID, "uproxide.happy_textures"
};

// They use the mod above, but not for anything that's part of a level
static constexpr std::array<std::string_view, 2> MENU_MODS = {
    "uproxide.happy_textures", "alphalaneous.tinker"
};

// What nearly all of a level is made of
static constexpr std::array<std::string_view, 12> OBJECT_CLASSES = {
    "GameObject", "EnhancedGameObject", "EffectGameObject", "CCSpritePlus", "CCSprite",
    "KeyframeGameObject", "KeyframeAnimTriggerObject", "EnhancedTriggerObject", "SpawnTriggerGameObject",
    "EnterEffectObject", "CameraTriggerGameObject", "TransformTriggerGameObject"
};

static Hook* autoreleaseHook = nullptr;

static bool isAnyoneLooking = false;
static bool canSkipMods = false;
static thread_local bool isCreatingObjects = false;

// Classes with a file in one of the texture packs
static std::unordered_set<std::string> packClasses;
static std::unordered_map<const std::type_info*, bool> skippedClasses;

static bool contains(std::span<const std::string_view> ids, std::string_view id) {
    return std::ranges::find(ids, id) != ids.end();
}

// Returns false if one of the mods might need every object
static bool findWatchers() {
    isAnyoneLooking = false;

    if (!autoreleaseHook)
        return true;

    bool isClassEnough = true;

    for (auto mod : Loader::get()->getAllMods()) {
        if (!mod->isLoaded() || mod == Mod::get())
            continue;

        for (auto hook : mod->getHooks()) {
            if (!hook->isEnabled() || hook->getAddress() != autoreleaseHook->getAddress())
                continue;

            isAnyoneLooking = true;
            isClassEnough  &= contains(CLASS_NAME_MODS, mod->getID());
        }

        for (auto& dependency : mod->getMetadata().getDependencies()) {
            if (dependency.getID() == CLASS_LISTENER_ID)
                isClassEnough &= contains(MENU_MODS, mod->getID());
        }
    }

    return !isAnyoneLooking || isClassEnough;
}

static void findPackClasses() {
    packClasses.clear();
    skippedClasses.clear();

    for (auto& path : CCFileUtils::get()->getSearchPaths()) {
        std::error_code error;
        auto folder = std::filesystem::path(utils::string::utf8ToWide(std::string(path))) / "ui";

        for (auto& file : std::filesystem::directory_iterator(folder, error)) {
            auto name = utils::string::wideToUtf8(file.path().filename().native());
            packClasses.insert(name.substr(0, name.find('.')));
        }
    }
}

static bool isSkipped(CCObject* object) {
    auto [it, isNew] = skippedClasses.try_emplace(&typeid(*object), false);

    if (isNew) {
        auto name = std::string(cocos::getObjectName(object));
        if (auto end = name.rfind("::"); end != std::string::npos)
            name.erase(0, end + 2);

        // Only what objects are made of, and the lists that are used to create them
        bool isPartOfLevel = typeinfo_cast<CCSprite*>(object) || !typeinfo_cast<CCNode*>(object);
        it->second = isPartOfLevel && !packClasses.contains(name);
    }

    return it->second;
}

bool updateObjectWatchers() {
    canSkipMods = false;

    if (!findWatchers())
        return false;

    if (!isAnyoneLooking || !Mod::get()->getSettingValue<bool>("fast_loading"))
        return true;

    findPackClasses();

    if (auto result = autoreleaseHook->enable(); !result)
        log::warn("Unable to create objects directly: {}", result.unwrapErr());
    else
        canSkipMods = true;

    return true;
}

bool areObjectsChangedByPack() {
    return canSkipMods && std::ranges::any_of(OBJECT_CLASSES, [](std::string_view name) {
        return packClasses.contains(std::string(name));
    });
}

ObjectCreationScope::ObjectCreationScope() {
    isCreatingObjects = canSkipMods;
}

ObjectCreationScope::~ObjectCreationScope() {
    isCreatingObjects = false;
}

class $modify(CreationCCObject, CCObject) {
    static void onModify(auto& self) {
        // Nearly everything goes through this, so it's only there when it's needed
        if (auto result = self.getHook("cocos2d::CCObject::autorelease")) {
            autoreleaseHook = result.unwrap();
            autoreleaseHook->setPriority(Priority::First);
            autoreleaseHook->setAutoEnable(false);
        }
    }

    CCObject* autorelease() {
        if (!isCreatingObjects || !isSkipped(this))
            return CCObject::autorelease();

        CCPoolManager::sharedPoolManager()->addObject(this);
        return this;
    }
};

class $modify(CreationPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        updateObjectWatchers();
        return PlayLayer::init(level, dontCreateObjects);
    }

    void processCreateObjectsFromSetup() {
        ObjectCreationScope scope;
        PlayLayer::processCreateObjectsFromSetup();
    }
};
