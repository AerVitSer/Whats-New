#include "UnlockTracker.hpp"

using namespace geode::prelude;

namespace whatsnew {

namespace {
    constexpr std::array<IconType, 12> kGarageIconTypes = {
        IconType::Cube,
        IconType::Ship,
        IconType::Ball,
        IconType::Ufo,
        IconType::Wave,
        IconType::Robot,
        IconType::Spider,
        IconType::Swing,
        IconType::Jetpack,
        IconType::Special,
        IconType::ShipFire,
        IconType::DeathEffect
    };

    constexpr std::array<int, 3> kSpecialItemIds = { 18, 19, 20 };

    constexpr int kMaxColorId = 106;
}

UnlockTracker& UnlockTracker::get() {
    static UnlockTracker instance;
    return instance;
}

void UnlockTracker::resetLoadedState() {
    m_loaded = false;
    m_loadedProfile.clear();
    m_knownUnlocked.clear();
    m_unseen.clear();
    m_pendingViewed.clear();
}

std::string UnlockTracker::currentProfileKey() const {
    if (auto* am = GJAccountManager::get()) {
        if (am->m_accountID != 0) {
            return fmt::format("acc-{}", am->m_accountID);
        }
    }
    return "local";
}

std::string UnlockTracker::categoryKey(IconType type) {
    switch (type) {
        case IconType::Cube: return "cube";
        case IconType::Ship: return "ship";
        case IconType::Ball: return "ball";
        case IconType::Ufo: return "ufo";
        case IconType::Wave: return "wave";
        case IconType::Robot: return "robot";
        case IconType::Spider: return "spider";
        case IconType::Swing: return "swing";
        case IconType::Jetpack: return "jetpack";
        case IconType::Special: return "trail";
        case IconType::ShipFire: return "shipfire";
        case IconType::DeathEffect: return "death";
        case IconType::Item: return "item";
        default: return "unknown";
    }
}

std::string UnlockTracker::categoryKey(UnlockType type) {
    switch (type) {
        case UnlockType::Col1: return "col1";
        case UnlockType::Col2: return "col2";
        default: return "unknown";
    }
}

std::string UnlockTracker::makeItemKey(std::string const& category, int id) {
    return fmt::format("{}:{}", category, id);
}

bool UnlockTracker::parseItemKey(std::string const& key, std::string& outCategory, int& outId) {
    auto sep = key.find(':');
    if (sep == std::string::npos) return false;
    outCategory = key.substr(0, sep);
    auto res = geode::utils::numFromString<int>(key.substr(sep + 1));
    if (!res) return false;
    outId = res.unwrap();
    return true;
}

bool UnlockTracker::isItemCurrentlyUnlocked(std::string const& category, int id) const {
    auto* gm = GameManager::get();
    if (!gm) return false;

    if (category == "col1") return gm->isColorUnlocked(id, UnlockType::Col1);
    if (category == "col2") return gm->isColorUnlocked(id, UnlockType::Col2);
    if (category == "item") return gm->isIconUnlocked(id, IconType::Item);

    for (auto type : kGarageIconTypes) {
        if (categoryKey(type) == category) {
            return gm->isIconUnlocked(id, type);
        }
    }
    return false;
}

std::map<std::string, std::set<int>> UnlockTracker::collectCurrentUnlocked() const {
    std::map<std::string, std::set<int>> unlocked;
    auto* gm = GameManager::get();
    if (!gm) return unlocked;

    for (auto type : kGarageIconTypes) {
        auto key = categoryKey(type);
        int count = gm->countForType(type);
        auto& set = unlocked[key];
        for (int id = 1; id <= count; ++id) {
            if (gm->isIconUnlocked(id, type)) {
                set.insert(id);
            }
        }
    }

    {
        auto& itemSet = unlocked["item"];
        for (int id : kSpecialItemIds) {
            if (gm->isIconUnlocked(id, IconType::Item)) {
                itemSet.insert(id);
            }
        }
    }

    {
        auto& col1Set = unlocked["col1"];
        auto& col2Set = unlocked["col2"];
        for (int id = 0; id <= kMaxColorId; ++id) {
            if (gm->isColorUnlocked(id, UnlockType::Col1)) {
                col1Set.insert(id);
            }
            if (gm->isColorUnlocked(id, UnlockType::Col2)) {
                col2Set.insert(id);
            }
        }
    }

    return unlocked;
}

void UnlockTracker::ensureLoaded() {
    auto profile = currentProfileKey();
    if (m_loaded && m_loadedProfile == profile) return;

    m_loadedProfile = profile;
    m_knownUnlocked.clear();
    m_unseen.clear();
    m_pendingViewed.clear();

    auto mod = Mod::get();
    auto knownKey = fmt::format("known-{}", profile);
    auto unseenKey = fmt::format("unseen-{}", profile);

    if (mod->hasSavedValue(knownKey)) {
        auto knownMap = mod->getSavedValue<std::map<std::string, std::vector<int>>>(knownKey);
        for (auto const& [cat, ids] : knownMap) {
            m_knownUnlocked[cat].insert(ids.begin(), ids.end());
        }
    } else {
        m_knownUnlocked = collectCurrentUnlocked();
        save();
    }

    if (mod->hasSavedValue(unseenKey)) {
        auto unseenMap = mod->getSavedValue<std::map<std::string, std::vector<int>>>(unseenKey);
        for (auto const& [cat, ids] : unseenMap) {
            m_unseen[cat].insert(ids.begin(), ids.end());
        }
    }

    m_loaded = true;
}

void UnlockTracker::save() {
    if (m_loadedProfile.empty()) return;
    auto mod = Mod::get();

    std::map<std::string, std::vector<int>> knownOut;
    for (auto const& [cat, ids] : m_knownUnlocked) {
        knownOut[cat] = std::vector<int>(ids.begin(), ids.end());
    }

    std::map<std::string, std::vector<int>> unseenOut;
    for (auto const& [cat, ids] : m_unseen) {
        if (!ids.empty()) {
            unseenOut[cat] = std::vector<int>(ids.begin(), ids.end());
        }
    }

    mod->setSavedValue(fmt::format("known-{}", m_loadedProfile), knownOut);
    mod->setSavedValue(fmt::format("unseen-{}", m_loadedProfile), unseenOut);
}

void UnlockTracker::scanForNewUnlocks() {
    ensureLoaded();

    auto current = collectCurrentUnlocked();
    std::vector<std::pair<std::string, int>> newlyUnlocked;

    for (auto const& [cat, ids] : current) {
        auto const& knownSet = m_knownUnlocked[cat];
        for (int id : ids) {
            if (!knownSet.contains(id)) {
                newlyUnlocked.emplace_back(cat, id);
            }
        }
    }

    bool removedAny = false;
    for (auto& [cat, unseenSet] : m_unseen) {
        for (auto it = unseenSet.begin(); it != unseenSet.end();) {
            if (!current[cat].contains(*it)) {
                it = unseenSet.erase(it);
                removedAny = true;
            } else {
                ++it;
            }
        }
    }

    if (newlyUnlocked.empty()) {
        if (removedAny) save();
        return;
    }

    bool ignoreMass = Mod::get()->getSettingValue<bool>("ignore-mass-unlock");
    if (ignoreMass && newlyUnlocked.size() >= 40) {
        for (auto const& [cat, id] : newlyUnlocked) {
            m_knownUnlocked[cat].insert(id);
        }
        save();
        return;
    }

    for (auto const& [cat, id] : newlyUnlocked) {
        m_knownUnlocked[cat].insert(id);
        m_unseen[cat].insert(id);
    }
    save();
}

bool UnlockTracker::hasAnyUnseen() {
    ensureLoaded();
    for (auto const& [cat, ids] : m_unseen) {
        if (!ids.empty()) return true;
    }
    return false;
}

bool UnlockTracker::hasUnseenInCategory(std::string const& category) {
    ensureLoaded();
    auto it = m_unseen.find(category);
    return it != m_unseen.end() && !it->second.empty();
}

bool UnlockTracker::hasUnseenForGarageTab(IconType tabType) {
    if (tabType == IconType::Special) {
        return hasUnseenInCategory("trail")
            || hasUnseenInCategory("shipfire")
            || hasUnseenInCategory("item");
    }
    return hasUnseenInCategory(categoryKey(tabType));
}

bool UnlockTracker::hasUnseenOnGaragePage(IconType tabType, int page) {
    ensureLoaded();
    if (tabType == IconType::Special) return false;

    auto cat = categoryKey(tabType);
    auto it = m_unseen.find(cat);
    if (it == m_unseen.end() || it->second.empty()) return false;

    for (int id : it->second) {
        if ((id - 1) / 36 == page) {
            return true;
        }
    }
    return false;
}

bool UnlockTracker::hasUnseenAnyColor() {
    return hasUnseenInCategory("col1") || hasUnseenInCategory("col2");
}

bool UnlockTracker::isUnseen(std::string const& category, int id) {
    ensureLoaded();
    auto it = m_unseen.find(category);
    return it != m_unseen.end() && it->second.contains(id);
}

void UnlockTracker::markSeen(std::string const& category, int id) {
    ensureLoaded();
    auto it = m_unseen.find(category);
    if (it != m_unseen.end() && it->second.erase(id) > 0) {
        if (it->second.empty()) {
            m_unseen.erase(it);
        }
        save();
    }
}

void UnlockTracker::markCategorySeen(std::string const& category) {
    ensureLoaded();
    if (m_unseen.erase(category) > 0) {
        save();
    }
}

void UnlockTracker::clearAllUnseen() {
    ensureLoaded();
    m_unseen.clear();
    m_pendingViewed.clear();
    save();
}

void UnlockTracker::queueViewed(std::string const& category, int id) {
    if (!isUnseen(category, id)) return;
    for (auto const& [c, existingId] : m_pendingViewed) {
        if (c == category && existingId == id) return;
    }
    m_pendingViewed.emplace_back(category, id);
}

void UnlockTracker::flushViewedQueue() {
    ensureLoaded();
    if (m_pendingViewed.empty()) return;

    bool changed = false;
    for (auto const& [cat, id] : m_pendingViewed) {
        auto it = m_unseen.find(cat);
        if (it != m_unseen.end() && it->second.erase(id) > 0) {
            changed = true;
            if (it->second.empty()) {
                m_unseen.erase(it);
            }
        }
    }
    m_pendingViewed.clear();

    if (changed) {
        save();
    }
}

void UnlockTracker::clearViewedQueue() {
    m_pendingViewed.clear();
}

}