#include "BlockedUsersTracker.hpp"
#include <vector>

using namespace geode::prelude;

namespace avsqol {

BlockedUsersTracker& BlockedUsersTracker::get() {
    static BlockedUsersTracker instance;
    return instance;
}

void BlockedUsersTracker::reset() {
    m_loaded = false;
    m_fetchedFromServer = false;
    m_requestedThisSession = false;
    m_waitingBlockedResponse = false;
    m_loadedProfile.clear();
    m_blockedIds.clear();
    m_userToAccount.clear();
}

std::string BlockedUsersTracker::currentProfileKey() const {
    if (auto* am = GJAccountManager::get()) {
        if (am->m_accountID != 0) {
            return fmt::format("acc-{}", am->m_accountID);
        }
    }
    return "local";
}

void BlockedUsersTracker::ensureLoaded() {
    auto profile = currentProfileKey();
    if (m_loaded && m_loadedProfile == profile) return;

    m_loadedProfile = profile;
    m_blockedIds.clear();

    auto key = fmt::format("blocked-{}", profile);
    if (Mod::get()->hasSavedValue(key)) {
        auto saved = Mod::get()->getSavedValue<std::vector<int>>(key);
        m_blockedIds.insert(saved.begin(), saved.end());
    }

    m_loaded = true;
}

void BlockedUsersTracker::save() {
    if (m_loadedProfile.empty()) return;
    std::vector<int> out(m_blockedIds.begin(), m_blockedIds.end());
    Mod::get()->setSavedValue(fmt::format("blocked-{}", m_loadedProfile), out);
}

void BlockedUsersTracker::markBlockedListRequested() {
    m_requestedThisSession = true;
    m_waitingBlockedResponse = true;
}

void BlockedUsersTracker::onUserListCompleted(std::string const& response, std::string const& tag) {
    ensureLoaded();
    auto* glm = GameLevelManager::sharedState();
    if (!glm) return;

    bool isBlockedTag = tag.find('1') != std::string::npos
        || tag.find("blocked") != std::string::npos
        || tag.find("Blocked") != std::string::npos;

    if (!isBlockedTag && !m_waitingBlockedResponse) {
        return;
    }

    m_waitingBlockedResponse = false;

    if (response == "-1") {
        return;
    }

    auto* list = glm->getStoredUserList(UserListType::Blocked);
    if (!list) {
        if (response == "-2") {
            m_fetchedFromServer = true;
            m_blockedIds.clear();
            save();
        }
        return;
    }

    if (list->count() == 0 && response != "-2" && !isBlockedTag) {
        return;
    }

    m_fetchedFromServer = true;
    m_blockedIds.clear();
    for (auto* score : CCArrayExt<GJUserScore*>(list)) {
        if (score && score->m_accountID > 0) {
            m_blockedIds.insert(score->m_accountID);
            if (score->m_userID > 0) {
                m_userToAccount[score->m_userID] = score->m_accountID;
            }
        }
    }
    save();
}

void BlockedUsersTracker::ensureFetchedOnce() {
    ensureLoaded();
    auto* am = GJAccountManager::get();
    if (!am || am->m_accountID == 0) return;

    auto* glm = GameLevelManager::sharedState();
    if (!glm) return;

    if (auto* list = glm->getStoredUserList(UserListType::Blocked)) {
        if (list->count() > 0 && !m_fetchedFromServer) {
            m_fetchedFromServer = true;
            m_blockedIds.clear();
            for (auto* score : CCArrayExt<GJUserScore*>(list)) {
                if (score && score->m_accountID > 0) {
                    m_blockedIds.insert(score->m_accountID);
                    if (score->m_userID > 0) {
                        m_userToAccount[score->m_userID] = score->m_accountID;
                    }
                }
            }
            save();
            return;
        }
    }

    if (!m_requestedThisSession) {
        markBlockedListRequested();
        glm->getUserList(UserListType::Blocked);
    }
}

void BlockedUsersTracker::mapUserToAccount(int userID, int accountID) {
    if (userID > 0 && accountID > 0) {
        m_userToAccount[userID] = accountID;
    }
}

int BlockedUsersTracker::resolveAccountID(int userID, int accountID) const {
    if (accountID > 0) return accountID;
    if (userID > 0) {
        auto it = m_userToAccount.find(userID);
        if (it != m_userToAccount.end()) {
            return it->second;
        }
    }
    return 0;
}

bool BlockedUsersTracker::isBlocked(int accountID) {
    if (accountID <= 0) return false;
    ensureLoaded();
    return m_blockedIds.contains(accountID);
}

bool BlockedUsersTracker::isCommentBlocked(GJComment* comment, int fallbackAccountID) {
    if (!comment) return false;
    if (comment->m_userID > 0 && comment->m_accountID > 0) {
        mapUserToAccount(comment->m_userID, comment->m_accountID);
    }
    int accId = resolveAccountID(comment->m_userID, comment->m_accountID);
    if (accId <= 0) accId = fallbackAccountID;
    return isBlocked(accId);
}

void BlockedUsersTracker::addBlocked(int accountID) {
    if (accountID <= 0) return;
    ensureLoaded();
    if (m_blockedIds.insert(accountID).second) {
        save();
    }
}

void BlockedUsersTracker::removeBlocked(int accountID) {
    if (accountID <= 0) return;
    ensureLoaded();
    if (m_blockedIds.erase(accountID) > 0) {
        save();
    }
}

}