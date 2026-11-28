#pragma once

#include <Geode/Geode.hpp>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace whatsnew {

class UnlockTracker {
public:
    static UnlockTracker& get();

    void resetLoadedState();

    void scanForNewUnlocks();

    bool hasAnyUnseen();
    bool hasUnseenInCategory(std::string const& category);
    bool hasUnseenForGarageTab(IconType tabType);
    bool hasUnseenOnGaragePage(IconType tabType, int page);
    bool hasUnseenAnyColor();
    bool isUnseen(std::string const& category, int id);

    void markSeen(std::string const& category, int id);
    void markCategorySeen(std::string const& category);
    void clearAllUnseen();

    void queueViewed(std::string const& category, int id);
    void flushViewedQueue();
    void clearViewedQueue();

    static std::string categoryKey(IconType type);
    static std::string categoryKey(UnlockType type);
    static std::string makeItemKey(std::string const& category, int id);
    static bool parseItemKey(std::string const& key, std::string& outCategory, int& outId);

private:
    UnlockTracker() = default;

    std::string currentProfileKey() const;
    void ensureLoaded();
    void save();
    std::map<std::string, std::set<int>> collectCurrentUnlocked() const;
    bool isItemCurrentlyUnlocked(std::string const& category, int id) const;

    bool m_loaded = false;
    std::string m_loadedProfile;
    std::map<std::string, std::set<int>> m_knownUnlocked;
    std::map<std::string, std::set<int>> m_unseen;
    std::vector<std::pair<std::string, int>> m_pendingViewed;
};

}