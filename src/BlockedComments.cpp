#include <Geode/Geode.hpp>
#include <Geode/modify/GameLevelManager.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/InfoLayer.hpp>
#include <Geode/modify/ProfilePage.hpp>

#include "BlockedUsersTracker.hpp"

using namespace geode::prelude;
using namespace avsqol;

namespace {
    bool isHideBlockedEnabled() {
        return Mod::get()->getSettingValue<bool>("hide-blocked-comments");
    }

    void refreshOpenCommentBrowsers();
}

class $modify(AVSBlockedInfoLayer, InfoLayer) {
    struct Fields {
        Ref<CCArray> m_rawComments;
    };

    void setupCommentsBrowser(CCArray* comments) {
        m_fields->m_rawComments = comments;

        if (!comments || !isHideBlockedEnabled()) {
            InfoLayer::setupCommentsBrowser(comments);
            return;
        }

        BlockedUsersTracker::get().ensureFetchedOnce();

        auto* filtered = CCArray::create();
        for (auto* comment : CCArrayExt<GJComment*>(comments)) {
            if (!comment) continue;
            if (comment->m_accountID > 0 && BlockedUsersTracker::get().isBlocked(comment->m_accountID)) {
                continue;
            }
            filtered->addObject(comment);
        }

        InfoLayer::setupCommentsBrowser(filtered);
    }

    void refreshBlockedFilter() {
        if (m_fields->m_rawComments) {
            this->setupCommentsBrowser(m_fields->m_rawComments);
        }
    }
};

class $modify(AVSBlockedProfileLayer, ProfilePage) {
    struct Fields {
        Ref<CCArray> m_rawComments;
    };

    void setupCommentsBrowser(CCArray* comments) {
        m_fields->m_rawComments = comments;

        if (!comments || !isHideBlockedEnabled()) {
            ProfilePage::setupCommentsBrowser(comments);
            return;
        }

        BlockedUsersTracker::get().ensureFetchedOnce();

        auto* filtered = CCArray::create();
        for (auto* comment : CCArrayExt<GJComment*>(comments)) {
            if (!comment) continue;
            int accId = comment->m_accountID > 0 ? comment->m_accountID : m_accountID;
            if (accId > 0 && BlockedUsersTracker::get().isBlocked(accId)) {
                continue;
            }
            filtered->addObject(comment);
        }

        ProfilePage::setupCommentsBrowser(filtered);
    }

    void refreshBlockedFilter() {
        if (m_fields->m_rawComments) {
            this->setupCommentsBrowser(m_fields->m_rawComments);
        }
    }
};

namespace {
    void refreshOpenCommentBrowsers() {
        auto* scene = CCDirector::get()->getRunningScene();
        if (!scene) return;

        for (auto* child : CCArrayExt<CCNode*>(scene->getChildren())) {
            if (auto* info = typeinfo_cast<InfoLayer*>(child)) {
                static_cast<AVSBlockedInfoLayer*>(info)->refreshBlockedFilter();
            } else if (auto* profile = typeinfo_cast<ProfilePage*>(child)) {
                static_cast<AVSBlockedProfileLayer*>(profile)->refreshBlockedFilter();
            }
        }
    }
}

class $modify(AVSBlockedLevelManager, GameLevelManager) {
    void dataLoaded(DS_Dictionary* dict) {
        GameLevelManager::dataLoaded(dict);
        BlockedUsersTracker::get().reset();
    }

    bool blockUser(int accountID) {
        bool ok = GameLevelManager::blockUser(accountID);
        if (ok) {
            BlockedUsersTracker::get().addBlocked(accountID);
            refreshOpenCommentBrowsers();
        }
        return ok;
    }

    bool unblockUser(int id) {
        bool ok = GameLevelManager::unblockUser(id);
        if (ok) {
            BlockedUsersTracker::get().removeBlocked(id);
            refreshOpenCommentBrowsers();
        }
        return ok;
    }

    void onGetUserListCompleted(std::string response, std::string tag) {
        GameLevelManager::onGetUserListCompleted(response, tag);
        BlockedUsersTracker::get().syncFromStoredList();
        refreshOpenCommentBrowsers();
    }
};

class $modify(AVSBlockedMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        if (isHideBlockedEnabled()) {
            BlockedUsersTracker::get().ensureFetchedOnce();
        }
        return true;
    }
};