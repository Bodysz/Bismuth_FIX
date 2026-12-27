#include <Geode/Geode.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/utils/web.hpp>

using namespace geode::prelude;

#define RELEASE_URL     "https://github.com/Bodysz/IliasHDZFork/releases/latest/download/"
#define RELEASE_INFO    RELEASE_URL "mod.json"
#define RELEASE_PACKAGE RELEASE_URL "IliasHDZfork.Bismuth.geode"

static bool isNewVersion(const ModMetadata& info) {
    auto mod = Mod::get();

    if (info.hasErrors() || info.getID() != mod->getID() || info.getVersion() <= mod->getVersion())
        return false;

    // Newer versions could be made for another version of the game or Geode
    if (auto result = info.checkTargetVersions(); !result) {
        log::info("Skipping update to {}: {}", info.getVersion(), result.unwrapErr());
        return false;
    }

    return true;
}

static Result<> checkPackage(const ByteVector& package, const VersionInfo& version) {
    GEODE_UNWRAP_INTO(auto zip, file::Unzip::create(package));
    GEODE_UNWRAP_INTO(auto data, zip.extract("mod.json"));
    GEODE_UNWRAP_INTO(auto json, matjson::parse(std::string(data.begin(), data.end())));

    auto info = ModMetadata::create(json);
    if (info.getID() != Mod::get()->getID() || info.getVersion() != version)
        return Err("The package is for {} {}", info.getID(), info.getVersion());

    // Reads all of it, this fails if a part of the file is missing
    GEODE_UNWRAP(zip.extract(Mod::get()->getMetadata().getBinaryName().view()));

    return Ok();
}

static Result<> installPackage(const web::WebResponse& response, const VersionInfo& version) {
    if (!response.ok())
        return Err("The download failed with code {}", response.code());

    GEODE_UNWRAP(checkPackage(response.data(), version));

    // Geode only looks at this file while the game is starting
    GEODE_UNWRAP(file::writeBinarySafe(Mod::get()->getPackagePath(), response.data()));

    return Ok();
}

static void downloadUpdate(const VersionInfo& version) {
    log::info("Downloading {}", version);

    async::spawn(web::WebRequest().get(RELEASE_PACKAGE), [version](web::WebResponse response) {
        if (auto result = installPackage(response, version); !result) {
            log::warn("Unable to update to {}: {}", version, result.unwrapErr());
            return;
        }

        log::info("Updated to {}", version);

        Notification::create(
            fmt::format("Bismuth {} will be used after a restart", version),
            NotificationIcon::Success, 3.0f
        )->show();
    });
}

$on_game(Loaded) {
    if (!Mod::get()->getSettingValue<bool>("auto_update"))
        return;

    auto request = web::WebRequest().timeout(asp::Duration::fromSecs(15));

    async::spawn(request.get(RELEASE_INFO), [](web::WebResponse response) {
        auto json = response.json();
        if (!response.ok() || !json) {
            log::info("Unable to look for updates, code {}", response.code());
            return;
        }

        auto info = ModMetadata::create(json.unwrap());
        if (isNewVersion(info))
            downloadUpdate(info.getVersion());
    });
}
