#pragma once

#include <Geode/Geode.hpp>
#include <set>
#include <string>

namespace avsqol {

class BlockedUsersTracker {
public:
    static BlockedUsersTracker& get();

    void reset();
    void ensureFetchedOnce();
    void syncFromStoredList();

    bool isBlocked(int accountID);
    void addBlocked(int accountID);
    void removeBlocked(int accountID);

private:
    BlockedUsersTracker() = default;

    std::string currentProfileKey() const;
    void ensureLoaded();
    void save();

    bool m_loaded = false;
    bool m_fetchedThisSession = false;
    std::string m_loadedProfile;
    std::set<int> m_blockedIds;
};

}