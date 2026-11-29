#include <Geode/Geode.hpp>
#include <Geode/modify/ProfilePage.hpp>
#include <Geode/utils/NodeIDs.hpp>

using namespace geode::prelude;

class $modify(AVSDiamondsProfilePage, ProfilePage) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("ProfilePage::loadPageFromUserInfo", "geode.node-ids");
    }

    void loadPageFromUserInfo(GJUserScore* score) {
        ProfilePage::loadPageFromUserInfo(score);

        if (!Mod::get()->getSettingValue<bool>("restore-profile-diamonds")) return;
        if (!score || score->m_friendReqStatus == 2) return;
        if (!m_mainLayer) return;

        auto* statsMenu = typeinfo_cast<CCMenu*>(m_mainLayer->getChildByID("stats-menu"));
        if (!statsMenu) return;

        if (auto* oldContainer = statsMenu->getChildByID("diamonds-label-container"_spr)) {
            oldContainer->removeFromParent();
        }
        if (auto* oldIcon = statsMenu->getChildByID("diamonds-icon"_spr)) {
            oldIcon->removeFromParent();
        }
        if (statsMenu->getChildByID("diamonds-icon")) return;

        int diamonds = score->m_diamonds;
        if (m_ownProfile && diamonds == 0) {
            if (auto* gsm = GameStatsManager::sharedState()) {
                diamonds = gsm->getStat("13");
            }
        }

        float labelScale = 0.6f;
        if (auto* starsContainer = statsMenu->getChildByID("stars-label-container")) {
            if (auto* starsLabel = typeinfo_cast<CCLabelBMFont*>(starsContainer->getChildByID("stars-label"))) {
                labelScale = starsLabel->getScale();
            }
        }

        auto* diamondLabel = CCLabelBMFont::create(fmt::format("{}", diamonds).c_str(), "bigFont.fnt");
        if (!diamondLabel) return;
        diamondLabel->setID("diamonds-label"_spr);
        diamondLabel->setScale(labelScale);
        diamondLabel->setAnchorPoint({ 0.f, 0.5f });

        auto* diamondContainer = CCNode::create();
        diamondContainer->setID("diamonds-label-container"_spr);
        diamondContainer->setContentSize(diamondLabel->getScaledContentSize());
        diamondContainer->setLayoutOptions(
            AxisLayoutOptions::create()->setScaleLimits(0.f, 1.f)
        );
        diamondLabel->setPosition({ 0.f, diamondContainer->getContentSize().height / 2.f });
        diamondContainer->addChild(diamondLabel);

        auto* diamondSpr = CCSprite::createWithSpriteFrameName("GJ_diamondsIcon_001.png");
        if (!diamondSpr) return;
        diamondSpr->setID("diamonds-icon"_spr);
        diamondSpr->setZOrder(0);
        diamondSpr->setLayoutOptions(
            AxisLayoutOptions::create()
                ->setRelativeScale(0.9f)
                ->setScaleLimits(0.f, 1.f)
                ->setNextGap(7.f)
        );

        CCNode* anchor = statsMenu->getChildByID("moons-icon");
        if (!anchor) anchor = statsMenu->getChildByID("stars-icon");

        if (anchor) {
            statsMenu->insertAfter(diamondContainer, anchor);
            statsMenu->insertAfter(diamondSpr, diamondContainer);
        } else {
            statsMenu->addChild(diamondContainer);
            statsMenu->addChild(diamondSpr);
        }

        statsMenu->updateLayout();
    }
};