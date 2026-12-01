#include <Geode/Geode.hpp>
#include <dasshu.badgified/include/Badgified.hpp>

using namespace geode::prelude;

namespace {
    constexpr int kCreatorAccountID = 43914555;
    constexpr int kCreatorPlayerID = 370885392;
    constexpr auto kBadgeID = "aervitser-creator"_spr;
}

$on_mod(Loaded) {
    dasshu::badgified::waitForBadgified([] {
        dasshu::badgified::registerBadge(
            kBadgeID,
            "AVS QoL Creator",
            "Creator of <cy>AVS QoL Utilities</c> & <cg>What's New?</c>!",
            [](dasshu::badgified::Badge const& badge) {
                if (!Mod::get()->getSettingValue<bool>("creator-badge")) return;

                bool isCreator = false;
                if (badge.user) {
                    isCreator = badge.user->m_accountID == kCreatorAccountID
                        || badge.user->m_userID == kCreatorPlayerID;
                } else if (badge.location == dasshu::badgified::Location::InfoPopup) {
                    isCreator = true;
                }

                if (!isCreator) return;

                auto* spr = CCSprite::create("remi-badge.png"_spr);
                if (!spr) return;

                float maxDim = badge.location == dasshu::badgified::Location::InfoPopup ? 24.f : 18.f;
                geode::cocos::limitNodeSize(spr, { maxDim, maxDim }, 1.f, 0.05f);

                dasshu::badgified::showBadge(badge, spr);
            }
        );
    });
}