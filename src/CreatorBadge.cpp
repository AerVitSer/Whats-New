#include <Geode/Geode.hpp>
#include <Geode/modify/CommentCell.hpp>
#include <Geode/utils/NodeIDs.hpp>
#include "deps/Badgified.hpp"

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
            "Creator of <cy>AVS QoL & Utilities</c> & <cg>What's New?</c>!",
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

                if (badge.location == dasshu::badgified::Location::InfoPopup) {
                    geode::cocos::limitNodeSize(spr, { 135.f, 135.f }, 3.f, 0.05f);
                } else if (badge.location == dasshu::badgified::Location::Comment) {
                    geode::cocos::limitNodeSize(spr, { 16.f, 16.f }, 1.f, 0.05f);
                } else {
                    geode::cocos::limitNodeSize(spr, { 24.f, 24.f }, 1.f, 0.05f);
                }

                dasshu::badgified::showBadge(badge, spr);
            }
        );
    });
}

class $modify(AVSCommentBadgeFix, CommentCell) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("CommentCell::loadFromComment", "dasshu.badgified");
    }

    void loadFromComment(GJComment* comment) {
        CommentCell::loadFromComment(comment);

        if (!comment || !m_mainLayer) return;
        bool isCreator = comment->m_accountID == kCreatorAccountID
            || comment->m_userID == kCreatorPlayerID;
        if (!isCreator) return;

        auto* mainMenu = typeinfo_cast<CCMenu*>(m_mainLayer->getChildByID("main-menu"));
        if (!mainMenu) return;
        auto* userMenu = typeinfo_cast<CCMenu*>(mainMenu->getChildByID("user-menu"));
        if (!userMenu) return;
        auto* usernameMenu = typeinfo_cast<CCMenu*>(userMenu->getChildByID("username-menu"));
        if (!usernameMenu) return;

        auto* usernameBtn = usernameMenu->getChildByID("username-button");
        if (!usernameBtn) return;

        auto findBadgeNode = [](CCNode* container) -> CCNode* {
            if (!container) return nullptr;
            for (auto* child : CCArrayExt<CCNode*>(container->getChildren())) {
                auto id = child->getID();
                if (id.find("badgified") != std::string::npos || id.find("aervitser-creator") != std::string::npos) {
                    return child;
                }
            }
            return nullptr;
        };

        if (auto* badgeNode = findBadgeNode(usernameMenu)) {
            int nameIdx = usernameMenu->getChildren()->indexOfObject(usernameBtn);
            int badgeIdx = usernameMenu->getChildren()->indexOfObject(badgeNode);
            if (nameIdx >= 0 && badgeIdx >= 0 && badgeIdx < nameIdx) {
                badgeNode->retain();
                badgeNode->removeFromParentAndCleanup(false);
                usernameMenu->insertAfter(badgeNode, usernameBtn);
                badgeNode->release();
                usernameMenu->updateLayout();
            }
            return;
        }

        CCNode* misplaced = findBadgeNode(userMenu);
        if (!misplaced) misplaced = findBadgeNode(mainMenu);
        if (!misplaced) misplaced = findBadgeNode(m_mainLayer);

        if (misplaced) {
            misplaced->retain();
            misplaced->removeFromParentAndCleanup(false);
            usernameMenu->insertAfter(misplaced, usernameBtn);
            misplaced->release();
            usernameMenu->updateLayout();
            userMenu->updateLayout();
        }
    }
};