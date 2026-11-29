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
    m_fetchedThisSession = false;
    m_loadedProfile.clear();
    m_blockedIds.clear();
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

void BlockedUsersTracker::syncFromStoredList() {
    ensureLoaded();
    auto* glm = GameLevelManager::sharedState();
    if (!glm) return;

    auto* list = glm->getStoredUserList(static_cast<UserListType>(1));
    if (!list) return;

    m_blockedIds.clear();
    for (auto* score : CCArrayExt<GJUserScore*>(list)) {
        if (score && score->m_accountID > 0) {
            m_blockedIds.insert(score->m_accountID);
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

    if (glm->getStoredUserList(static_cast<UserListType>(1))) {
        if (!m_fetchedThisSession) {
            m_fetchedThisSession = true;
            syncFromStoredList();
        }
        return;
    }

    if (!m_fetchedThisSession) {
        m_fetchedThisSession = true;
        glm->getUserList(static_cast<UserListType>(1));
    }
}

bool BlockedUsersTracker::isBlocked(int accountID) {
    if (accountID <= 0) return false;
    ensureLoaded();
    return m_blockedIds.contains(accountID);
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