#include <Geode/Geode.hpp>
#include <Geode/modify/GameLevelManager.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/InfoLayer.hpp>
#include <Geode/modify/ProfilePage.hpp>
#include <Geode/modify/CommentCell.hpp>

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
            if (BlockedUsersTracker::get().isCommentBlocked(comment)) {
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

    void loadPageFromUserInfo(GJUserScore* score) {
        ProfilePage::loadPageFromUserInfo(score);
        if (score) {
            BlockedUsersTracker::get().mapUserToAccount(score->m_userID, score->m_accountID);
        }
    }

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
            if (BlockedUsersTracker::get().isCommentBlocked(comment, m_accountID)) {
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

class $modify(AVSBlockedCommentCell, CommentCell) {
    void loadFromComment(GJComment* comment) {
        CommentCell::loadFromComment(comment);

        if (!comment || !isHideBlockedEnabled()) return;

        if (comment->m_userID > 0 && comment->m_accountID > 0) {
            BlockedUsersTracker::get().mapUserToAccount(comment->m_userID, comment->m_accountID);
        }

        if (BlockedUsersTracker::get().isCommentBlocked(comment)) {
            this->setVisible(false);
            geode::Loader::get()->queueInMainThread([] {
                refreshOpenCommentBrowsers();
            });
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

    void getUserList(UserListType type) {
        if (type == UserListType::Blocked) {
            BlockedUsersTracker::get().markBlockedListRequested();
        }
        GameLevelManager::getUserList(type);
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
        BlockedUsersTracker::get().onUserListCompleted(response, tag);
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