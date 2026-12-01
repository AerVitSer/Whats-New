#pragma once

#include <Geode/Geode.hpp>
#include <map>
#include <set>
#include <string>

namespace avsqol {

class BlockedUsersTracker {
public:
    static BlockedUsersTracker& get();

    void reset();
    void ensureFetchedOnce();
    void markBlockedListRequested();
    void onUserListCompleted(std::string const& response, std::string const& tag);

    void mapUserToAccount(int userID, int accountID);
    int resolveAccountID(int userID, int accountID) const;

    bool isBlocked(int accountID);
    bool isCommentBlocked(GJComment* comment, int fallbackAccountID = 0);
    void addBlocked(int accountID);
    void removeBlocked(int accountID);

private:
    BlockedUsersTracker() = default;

    std::string currentProfileKey() const;
    void ensureLoaded();
    void save();

    bool m_loaded = false;
    bool m_fetchedFromServer = false;
    bool m_requestedThisSession = false;
    bool m_waitingBlockedResponse = false;
    std::string m_loadedProfile;
    std::set<int> m_blockedIds;
    std::map<int, int> m_userToAccount;
};

}