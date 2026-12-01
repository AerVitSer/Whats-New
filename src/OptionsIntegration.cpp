#include <Geode/Geode.hpp>
#include <ninxout.options_api/include/API.hpp>

using namespace geode::prelude;

namespace {
    void toggleSettingBool(std::string_view key) {
        auto* mod = Mod::get();
        bool next = !mod->getSettingValue<bool>(key);
        mod->setSettingValue(key, next);
    }

    void toggleRatioMode(std::string const& targetMode) {
        auto* mod = Mod::get();
        auto current = mod->getSettingValue<std::string>("aspect-ratio-lock");
        std::string next = (current == targetMode) ? "Off" : targetMode;
        mod->setSettingValue<std::string>("aspect-ratio-lock", next);
    }
}

$on_mod(Loaded) {
    OptionsAPI::addPreLevelSetting<bool>(
        "Softbody Icons",
        "softbody-icons-pre"_spr,
        [](GJGameLevel*) {
            toggleSettingBool("softbody-icons");
        },
        [](GJGameLevel*) -> bool {
            return Mod::get()->getSettingValue<bool>("softbody-icons");
        },
        "Gives player icons jello-like softbody physics (purely cosmetic)."
    );

    OptionsAPI::addMidLevelSetting<bool>(
        "Softbody Icons",
        "softbody-icons-mid"_spr,
        [](GJBaseGameLayer*) {
            toggleSettingBool("softbody-icons");
        },
        [](GJBaseGameLayer*) -> bool {
            return Mod::get()->getSettingValue<bool>("softbody-icons");
        },
        "Gives player icons jello-like softbody physics (purely cosmetic)."
    );

    OptionsAPI::addPreLevelSetting<bool>(
        "16:9 Ratio Lock",
        "aspect-16-9-pre"_spr,
        [](GJGameLevel*) {
            toggleRatioMode("16:9");
        },
        [](GJGameLevel*) -> bool {
            return Mod::get()->getSettingValue<std::string>("aspect-ratio-lock") == "16:9";
        },
        "Frames levels in a 16:9 aspect ratio without blocking inputs."
    );

    OptionsAPI::addMidLevelSetting<bool>(
        "16:9 Ratio Lock",
        "aspect-16-9-mid"_spr,
        [](GJBaseGameLayer*) {
            toggleRatioMode("16:9");
        },
        [](GJBaseGameLayer*) -> bool {
            return Mod::get()->getSettingValue<std::string>("aspect-ratio-lock") == "16:9";
        },
        "Frames levels in a 16:9 aspect ratio without blocking inputs."
    );

    OptionsAPI::addPreLevelSetting<bool>(
        "4:3 Ratio Lock",
        "aspect-4-3-pre"_spr,
        [](GJGameLevel*) {
            toggleRatioMode("4:3");
        },
        [](GJGameLevel*) -> bool {
            return Mod::get()->getSettingValue<std::string>("aspect-ratio-lock") == "4:3";
        },
        "Frames levels in a 4:3 aspect ratio without blocking inputs."
    );

    OptionsAPI::addMidLevelSetting<bool>(
        "4:3 Ratio Lock",
        "aspect-4-3-mid"_spr,
        [](GJBaseGameLayer*) {
            toggleRatioMode("4:3");
        },
        [](GJBaseGameLayer*) -> bool {
            return Mod::get()->getSettingValue<std::string>("aspect-ratio-lock") == "4:3";
        },
        "Frames levels in a 4:3 aspect ratio without blocking inputs."
    );
}