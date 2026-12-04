#include <Geode/Geode.hpp>
#include <Geode/modify/ProfilePage.hpp>
#include <Geode/modify/StarInfoPopup.hpp>
#include <Geode/modify/DemonInfoPopup.hpp>
#include <Geode/utils/NodeIDs.hpp>
#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace geode::prelude;

namespace {
    constexpr bool kProfilePopupsEnabled = false;
    bool g_openingOwnStatPopup = false;

    enum class StatKind {
        Stars,
        Moons,
        Demons
    };

    enum class ModeFilter {
        All,
        Classic,
        Platformer
    };

    enum class DiffFilter {
        All,
        Auto,
        Easy,
        Normal,
        Hard,
        Harder,
        Insane,
        DemonEasy,
        DemonMedium,
        DemonHard,
        DemonInsane,
        DemonExtreme
    };

    enum class SortMode {
        StarsDesc,
        NameAsc,
        IdAsc
    };

    struct BeatenFilter {
        StatKind kind = StatKind::Stars;
        ModeFilter mode = ModeFilter::All;
        DiffFilter diff = DiffFilter::All;
    };

    std::map<int, Ref<GJGameLevel>>& fetchedLevelCache() {
        static std::map<int, Ref<GJGameLevel>> cache;
        return cache;
    }

    int parseSuffixInt(std::string const& s, size_t prefixLen) {
        if (s.size() <= prefixLen) return 0;
        return geode::utils::numFromString<int>(s.substr(prefixLen)).unwrapOr(0);
    }

    bool isMainLevel(GJGameLevel* lvl) {
        if (!lvl) return false;
        int id = lvl->m_levelID.value();
        return static_cast<int>(lvl->m_levelType) == 1 || (id > 0 && (id <= 22 || (id >= 5001 && id <= 5004)));
    }

    int effectiveStars(GJGameLevel* lvl) {
        if (!lvl) return 0;
        int stars = lvl->m_stars.value();
        if (stars > 0) return stars;
        if (isMainLevel(lvl)) {
            switch (static_cast<int>(lvl->m_difficulty)) {
                case 1: return 2;
                case 2: return 3;
                case 3: return 4;
                case 4: return 6;
                case 5: return 8;
                default: return 10;
            }
        }
        return 0;
    }

    bool isLevelPlatformer(GJGameLevel* lvl) {
        return lvl && lvl->m_levelLength == 5;
    }

    bool isLevelDemon(GJGameLevel* lvl) {
        if (!lvl) return false;
        return lvl->m_demon.value() == 1 || effectiveStars(lvl) == 10;
    }

    DiffFilter classifyDemonDiff(GJGameLevel* lvl) {
        if (!lvl) return DiffFilter::DemonHard;
        if (isMainLevel(lvl)) {
            int id = lvl->m_levelID.value();
            if (id == 14 || id == 18 || id == 20) return DiffFilter::DemonEasy;
        }
        switch (lvl->m_demonDifficulty) {
            case 3: return DiffFilter::DemonEasy;
            case 4: return DiffFilter::DemonMedium;
            case 5: return DiffFilter::DemonInsane;
            case 6: return DiffFilter::DemonExtreme;
            default: return DiffFilter::DemonHard;
        }
    }

    DiffFilter classifyStarDiff(GJGameLevel* lvl) {
        int s = effectiveStars(lvl);
        if (s <= 1) return DiffFilter::Auto;
        if (s == 2) return DiffFilter::Easy;
        if (s == 3) return DiffFilter::Normal;
        if (s == 4 || s == 5) return DiffFilter::Hard;
        if (s == 6 || s == 7) return DiffFilter::Harder;
        if (s == 8 || s == 9) return DiffFilter::Insane;
        return classifyDemonDiff(lvl);
    }

    int difficultySpriteArg(GJGameLevel* lvl) {
        if (!lvl) return 0;
        if (isLevelDemon(lvl)) {
            switch (classifyDemonDiff(lvl)) {
                case DiffFilter::DemonEasy: return 7;
                case DiffFilter::DemonMedium: return 8;
                case DiffFilter::DemonHard: return 6;
                case DiffFilter::DemonInsane: return 9;
                case DiffFilter::DemonExtreme: return 10;
                default: return 6;
            }
        }
        switch (classifyStarDiff(lvl)) {
            case DiffFilter::Auto: return -1;
            case DiffFilter::Easy: return 1;
            case DiffFilter::Normal: return 2;
            case DiffFilter::Hard: return 3;
            case DiffFilter::Harder: return 4;
            case DiffFilter::Insane: return 5;
            default: return 0;
        }
    }

    std::string diffLabelText(DiffFilter d) {
        switch (d) {
            case DiffFilter::All: return "All";
            case DiffFilter::Auto: return "Auto";
            case DiffFilter::Easy: return "Easy";
            case DiffFilter::Normal: return "Normal";
            case DiffFilter::Hard: return "Hard";
            case DiffFilter::Harder: return "Harder";
            case DiffFilter::Insane: return "Insane";
            case DiffFilter::DemonEasy: return "Easy";
            case DiffFilter::DemonMedium: return "Med";
            case DiffFilter::DemonHard: return "Hard";
            case DiffFilter::DemonInsane: return "Insane";
            case DiffFilter::DemonExtreme: return "Extreme";
        }
        return "All";
    }

    bool matchesBeatenFilter(GJGameLevel* lvl, BeatenFilter const& f) {
        if (!lvl) return false;
        int stars = effectiveStars(lvl);
        if (stars <= 0) return false;

        bool plat = isLevelPlatformer(lvl);
        bool demon = isLevelDemon(lvl);

        if (f.kind == StatKind::Demons && !demon) return false;
        if (f.kind != StatKind::Demons && demon) return false;

        if (f.mode == ModeFilter::Classic && plat) return false;
        if (f.mode == ModeFilter::Platformer && !plat) return false;

        if (f.diff == DiffFilter::All) return true;
        if (demon) {
            return classifyDemonDiff(lvl) == f.diff;
        }
        return classifyStarDiff(lvl) == f.diff;
    }

    struct CollectedBeatenData {
        std::vector<Ref<GJGameLevel>> levels;
        std::vector<int> missingIDs;
    };

    CollectedBeatenData collectOwnBeatenLevels() {
        CollectedBeatenData data;
        auto* gsm = GameStatsManager::sharedState();
        auto* glm = GameLevelManager::sharedState();
        if (!gsm || !glm) return data;

        std::map<int, Ref<GJGameLevel>> byID;

        auto addLevel = [&](GJGameLevel* lvl) {
            if (!lvl) return;
            int id = lvl->m_levelID.value();
            if (id <= 0) return;
            if (effectiveStars(lvl) <= 0) return;
            if (!byID.contains(id)) {
                byID[id] = lvl;
            }
        };

        for (int id = 1; id <= 22; ++id) {
            if (gsm->hasCompletedMainLevel(id)) {
                if (auto* lvl = LevelTools::getLevel(id, true)) {
                    lvl->m_levelType = static_cast<GJLevelType>(1);
                    addLevel(lvl);
                }
            }
        }
        for (int id = 5001; id <= 5004; ++id) {
            if (gsm->hasCompletedMainLevel(id)) {
                if (auto* lvl = LevelTools::getLevel(id, true)) {
                    lvl->m_levelType = static_cast<GJLevelType>(1);
                    lvl->m_levelLength = 5;
                    addLevel(lvl);
                }
            }
        }

        if (glm->m_onlineLevels) {
            for (auto const& [key, lvl] : CCDictionaryExt<std::string_view, GJGameLevel*>(glm->m_onlineLevels)) {
                if (!lvl) continue;
                if (gsm->hasCompletedLevel(lvl) || (lvl->m_normalPercent.value() == 100 && effectiveStars(lvl) > 0)) {
                    addLevel(lvl);
                }
            }
        }

        if (glm->m_dailyLevels) {
            for (auto const& [key, lvl] : CCDictionaryExt<std::string_view, GJGameLevel*>(glm->m_dailyLevels)) {
                if (!lvl) continue;
                if (gsm->hasCompletedLevel(lvl) || (lvl->m_normalPercent.value() == 100 && effectiveStars(lvl) > 0)) {
                    addLevel(lvl);
                }
            }
        }

        for (auto const& [id, lvl] : fetchedLevelCache()) {
            addLevel(lvl);
        }

        std::set<int> missingSet;
        if (gsm->m_completedLevels) {
            for (auto const& [rawKey, val] : CCDictionaryExt<std::string_view, CCObject*>(gsm->m_completedLevels)) {
                std::string k(rawKey);
                int id = 0;
                if (k.starts_with("star_")) id = parseSuffixInt(k, 5);
                else if (k.starts_with("gstar_")) id = parseSuffixInt(k, 6);
                else if (k.starts_with("demon_")) id = parseSuffixInt(k, 6);
                else if (k.starts_with("gdemon_")) id = parseSuffixInt(k, 7);
                else if (k.starts_with("n_")) id = parseSuffixInt(k, 2);
                else if (k.starts_with("g_")) id = parseSuffixInt(k, 2);

                if (id <= 0) continue;
                if (id <= 22 || (id >= 5001 && id <= 5004)) continue;

                if (!byID.contains(id)) {
                    if (auto* saved = glm->getSavedLevel(id)) {
                        addLevel(saved);
                    } else {
                        missingSet.insert(id);
                    }
                }
            }
        }

        data.levels.reserve(byID.size());
        for (auto& [id, lvl] : byID) {
            data.levels.push_back(lvl);
        }
        data.missingIDs.assign(missingSet.begin(), missingSet.end());
        return data;
    }

    class BeatenLevelsPopup : public geode::Popup, public LevelManagerDelegate {
    protected:
        BeatenFilter m_filter;
        SortMode m_sort = SortMode::StarsDesc;
        std::vector<Ref<GJGameLevel>> m_allLevels;
        std::vector<int> m_missingIDs;
        size_t m_fetchCursor = 0;
        size_t m_lastBatchStart = 0;
        bool m_fetching = false;
        bool m_retriedBatch = false;
        LevelManagerDelegate* m_prevDelegate = nullptr;
        std::string m_activeBatchKey;

        Ref<CCMenu> m_filterMenu;
        Ref<CCLabelBMFont> m_statusLabel;
        Ref<CCMenuItemSpriteExtra> m_fetchBtn;
        Ref<CCLabelBMFont> m_fetchBtnLabel;
        Ref<geode::ScrollLayer> m_scroll;

        bool init(BeatenFilter filter) {
            if (!Popup::init(430.f, 272.f)) return false;

            m_filter = filter;
            this->setTitle(titleForFilter());

            auto winSize = m_mainLayer->getContentSize();

            auto* filterMenu = CCMenu::create();
            filterMenu->setPosition({ 0.f, 0.f });
            m_mainLayer->addChild(filterMenu, 5);
            m_filterMenu = filterMenu;

            auto* statusLbl = CCLabelBMFont::create("", "chatFont.fnt");
            statusLbl->setScale(0.55f);
            statusLbl->setColor({ 255, 235, 175 });
            statusLbl->setAnchorPoint({ 0.f, 0.5f });
            statusLbl->setPosition({ 18.f, 22.f });
            m_mainLayer->addChild(statusLbl, 5);
            m_statusLabel = statusLbl;

            auto* bottomMenu = CCMenu::create();
            bottomMenu->setPosition({ 0.f, 0.f });
            m_mainLayer->addChild(bottomMenu, 6);

            auto* fetchSpr = ButtonSprite::create("Fetch Missing", "goldFont.fnt", "GJ_button_01.png", 0.7f);
            fetchSpr->setScale(0.55f);
            auto* fetchBtn = CCMenuItemSpriteExtra::create(
                fetchSpr,
                this,
                menu_selector(BeatenLevelsPopup::onFetchMissing)
            );
            fetchBtn->setPosition({ winSize.width - 78.f, 22.f });
            bottomMenu->addChild(fetchBtn);
            m_fetchBtn = fetchBtn;
            m_fetchBtnLabel = typeinfo_cast<CCLabelBMFont*>(fetchSpr->getChildByType<CCLabelBMFont>(0));

            float listW = winSize.width - 28.f;
            float listH = 166.f;
            float listX = 14.f;
            float listY = 40.f;

            auto* listBg = CCScale9Sprite::create("square02b_001.png");
            listBg->setContentSize({ listW, listH });
            listBg->setColor({ 86, 46, 22 });
            listBg->setOpacity(240);
            listBg->setPosition({ winSize.width * 0.5f, listY + listH * 0.5f });
            m_mainLayer->addChild(listBg, 1);

            float scrollW = listW - 8.f;
            float scrollH = listH - 8.f;

            auto* clipContainer = CCNode::create();
            clipContainer->ignoreAnchorPointForPosition(false);
            clipContainer->setAnchorPoint({ 0.f, 0.f });
            clipContainer->setContentSize({ scrollW, scrollH });
            clipContainer->setPosition({ listX + 4.f, listY + 4.f });
            m_mainLayer->addChild(clipContainer, 3);

            auto* scroll = geode::ScrollLayer::create({ scrollW, scrollH }, true, true);
            scroll->ignoreAnchorPointForPosition(true);
            scroll->setAnchorPoint({ 0.f, 0.f });
            scroll->setPosition({ 0.f, 0.f });
            scroll->m_cutContent = true;
            clipContainer->addChild(scroll, 1);

            scroll->m_contentLayer->ignoreAnchorPointForPosition(true);
            scroll->m_contentLayer->setAnchorPoint({ 0.f, 0.f });
            m_scroll = scroll;

            reloadDataAndUI();
            return true;
        }

        std::string titleForFilter() const {
            if (m_filter.kind == StatKind::Demons) return "Beaten Demons";
            if (m_filter.kind == StatKind::Moons) return "Beaten Moon Levels";
            return "Beaten Star Levels";
        }

        void rebuildFilterChips() {
            if (!m_filterMenu) return;
            m_filterMenu->removeAllChildrenWithCleanup(true);

            auto size = m_mainLayer->getContentSize();
            float row1Y = size.height - 46.f;
            float row2Y = size.height - 66.f;

            auto addChip = [&](std::string const& text, bool active, CCPoint pos, SEL_MenuHandler cb, int tag) {
                auto* spr = ButtonSprite::create(
                    text.c_str(),
                    "goldFont.fnt",
                    active ? "GJ_button_02.png" : "GJ_button_05.png",
                    0.7f
                );
                spr->setScale(0.45f);
                auto* btn = CCMenuItemSpriteExtra::create(spr, this, cb);
                btn->setTag(tag);
                btn->setPosition(pos);
                m_filterMenu->addChild(btn);
            };

            addChip("All Modes", m_filter.mode == ModeFilter::All, { 52.f, row1Y }, menu_selector(BeatenLevelsPopup::onModeChip), 0);
            addChip("Classic", m_filter.mode == ModeFilter::Classic, { 118.f, row1Y }, menu_selector(BeatenLevelsPopup::onModeChip), 1);
            addChip("Platformer", m_filter.mode == ModeFilter::Platformer, { 188.f, row1Y }, menu_selector(BeatenLevelsPopup::onModeChip), 2);

            addChip("Stars/Demons", m_filter.kind != StatKind::Demons, { 276.f, row1Y }, menu_selector(BeatenLevelsPopup::onKindChip), 0);
            addChip("Demons", m_filter.kind == StatKind::Demons, { 344.f, row1Y }, menu_selector(BeatenLevelsPopup::onKindChip), 1);

            char const* sortName = m_sort == SortMode::StarsDesc ? "Sort: *" : (m_sort == SortMode::NameAsc ? "Sort: A-Z" : "Sort: ID");
            addChip(sortName, false, { 398.f, row1Y }, menu_selector(BeatenLevelsPopup::onCycleSort), 0);

            std::vector<DiffFilter> diffs;
            if (m_filter.kind == StatKind::Demons) {
                diffs = {
                    DiffFilter::All,
                    DiffFilter::DemonEasy,
                    DiffFilter::DemonMedium,
                    DiffFilter::DemonHard,
                    DiffFilter::DemonInsane,
                    DiffFilter::DemonExtreme
                };
            } else {
                diffs = {
                    DiffFilter::All,
                    DiffFilter::Auto,
                    DiffFilter::Easy,
                    DiffFilter::Normal,
                    DiffFilter::Hard,
                    DiffFilter::Harder,
                    DiffFilter::Insane
                };
            }

            float startX = 42.f;
            float stepX = (size.width - 84.f) / std::max<size_t>(1, diffs.size() - 1);
            for (size_t i = 0; i < diffs.size(); ++i) {
                DiffFilter d = diffs[i];
                addChip(
                    diffLabelText(d),
                    m_filter.diff == d,
                    { startX + static_cast<float>(i) * stepX, row2Y },
                    menu_selector(BeatenLevelsPopup::onDiffChip),
                    static_cast<int>(d)
                );
            }
        }

        void rebuildLevelList() {
            if (!m_scroll) return;
            auto* content = m_scroll->m_contentLayer;
            content->removeAllChildrenWithCleanup(true);

            std::vector<GJGameLevel*> filtered;
            for (auto& lvlRef : m_allLevels) {
                if (matchesBeatenFilter(lvlRef.data(), m_filter)) {
                    filtered.push_back(lvlRef.data());
                }
            }

            std::sort(filtered.begin(), filtered.end(), [this](GJGameLevel* a, GJGameLevel* b) {
                if (m_sort == SortMode::StarsDesc) {
                    int sa = effectiveStars(a);
                    int sb = effectiveStars(b);
                    if (sa != sb) return sa > sb;
                } else if (m_sort == SortMode::NameAsc) {
                    if (a->m_levelName != b->m_levelName) return a->m_levelName < b->m_levelName;
                }
                return a->m_levelID.value() < b->m_levelID.value();
            });

            auto scrollSize = m_scroll->getContentSize();
            float rowW = scrollSize.width - 4.f;
            float rowH = 34.f;
            float gap = 3.f;
            float totalH = gap + static_cast<float>(filtered.size()) * (rowH + gap);
            float contentH = std::max(scrollSize.height, totalH);
            content->setContentSize({ scrollSize.width, contentH });

            if (filtered.empty()) {
                auto* emptyLbl = CCLabelBMFont::create(
                    m_missingIDs.empty() ? "No matching beaten levels found" : "No cached matches yet - tap Fetch Missing",
                    "bigFont.fnt"
                );
                emptyLbl->setScale(0.38f);
                emptyLbl->setPosition({ scrollSize.width * 0.5f, contentH * 0.5f });
                content->addChild(emptyLbl);
            } else {
                float curY = contentH - gap;
                for (size_t i = 0; i < filtered.size(); ++i) {
                    auto* lvl = filtered[i];
                    curY -= rowH;

                    auto* row = CCNode::create();
                    row->ignoreAnchorPointForPosition(false);
                    row->setAnchorPoint({ 0.f, 0.f });
                    row->setContentSize({ rowW, rowH });
                    row->setPosition({ 2.f, curY });

                    auto* bg = CCScale9Sprite::create("square02b_001.png");
                    bg->setContentSize({ rowW, rowH });
                    bg->setColor((i % 2 == 0) ? ccColor3B{ 156, 84, 42 } : ccColor3B{ 136, 72, 34 });
                    bg->setOpacity(245);
                    bg->setPosition({ rowW * 0.5f, rowH * 0.5f });
                    row->addChild(bg, 0);

                    if (auto* diffSpr = GJDifficultySprite::create(difficultySpriteArg(lvl), GJDifficultyName::Short)) {
                        diffSpr->updateFeatureStateFromLevel(lvl);
                        diffSpr->setScale(0.46f);
                        diffSpr->setPosition({ 18.f, rowH * 0.5f });
                        row->addChild(diffSpr, 2);
                    }

                    std::string nameStr = lvl->m_levelName.empty() ? fmt::format("Level {}", lvl->m_levelID.value()) : std::string(lvl->m_levelName);
                    auto* nameLbl = CCLabelBMFont::create(nameStr.c_str(), "bigFont.fnt");
                    nameLbl->setAnchorPoint({ 0.f, 0.5f });
                    nameLbl->limitLabelWidth(215.f, 0.40f, 0.16f);
                    nameLbl->setPosition({ 36.f, rowH - 11.f });
                    row->addChild(nameLbl, 2);

                    std::string creator = lvl->m_creatorName.empty() ? "RobTop" : std::string(lvl->m_creatorName);
                    auto subStr = fmt::format(
                        "by {} | {} {} | ID {}",
                        creator,
                        effectiveStars(lvl),
                        isLevelPlatformer(lvl) ? "Moons" : "Stars",
                        lvl->m_levelID.value()
                    );
                    auto* subLbl = CCLabelBMFont::create(subStr.c_str(), "goldFont.fnt");
                    subLbl->setAnchorPoint({ 0.f, 0.5f });
                    subLbl->limitLabelWidth(235.f, 0.34f, 0.14f);
                    subLbl->setPosition({ 36.f, 10.f });
                    row->addChild(subLbl, 2);

                    auto* rowMenu = CCMenu::create();
                    rowMenu->setPosition({ 0.f, 0.f });
                    row->addChild(rowMenu, 3);

                    auto* openSpr = ButtonSprite::create("Open", "goldFont.fnt", "GJ_button_01.png", 0.7f);
                    openSpr->setScale(0.48f);
                    auto* openBtn = CCMenuItemSpriteExtra::create(
                        openSpr,
                        this,
                        menu_selector(BeatenLevelsPopup::onOpenLevel)
                    );
                    openBtn->setUserObject("level"_spr, lvl);
                    openBtn->setPosition({ rowW - 32.f, rowH * 0.5f });
                    rowMenu->addChild(openBtn);

                    content->addChild(row);
                    curY -= gap;
                }
            }

            content->setPosition({ 0.f, scrollSize.height - contentH });
            m_scroll->moveToTop();
            updateStatusText(filtered.size());
        }

        void updateStatusText(size_t shownCount) {
            if (m_statusLabel) {
                std::string text;
                if (m_fetching) {
                    text = fmt::format("Shown: {} | Fetching {}/{}...", shownCount, m_fetchCursor, m_missingIDs.size());
                } else if (!m_missingIDs.empty()) {
                    text = fmt::format("Shown: {} | Cached: {} | Unfetched: {}", shownCount, m_allLevels.size(), m_missingIDs.size());
                } else {
                    text = fmt::format("Shown: {} | Total cached: {}", shownCount, m_allLevels.size());
                }
                m_statusLabel->setString(text.c_str());
                m_statusLabel->limitLabelWidth(240.f, 0.55f, 0.25f);
            }

            if (m_fetchBtn) {
                m_fetchBtn->setVisible(!m_missingIDs.empty());
                m_fetchBtn->setEnabled(!m_fetching && !m_missingIDs.empty());
            }
            if (m_fetchBtnLabel && !m_missingIDs.empty()) {
                auto labelStr = m_fetching
                    ? fmt::format("Fetching...")
                    : fmt::format("Fetch ({})", m_missingIDs.size());
                m_fetchBtnLabel->setString(labelStr.c_str());
            }
        }

        void reloadDataAndUI() {
            auto collected = collectOwnBeatenLevels();
            m_allLevels = std::move(collected.levels);
            m_missingIDs = std::move(collected.missingIDs);
            this->setTitle(titleForFilter());
            rebuildFilterChips();
            rebuildLevelList();
        }

        void onModeChip(CCObject* sender) {
            int t = sender->getTag();
            m_filter.mode = t == 1 ? ModeFilter::Classic : (t == 2 ? ModeFilter::Platformer : ModeFilter::All);
            rebuildFilterChips();
            rebuildLevelList();
        }

        void onKindChip(CCObject* sender) {
            bool wantDemon = sender->getTag() == 1;
            if (wantDemon) {
                m_filter.kind = StatKind::Demons;
            } else {
                m_filter.kind = (m_filter.mode == ModeFilter::Platformer) ? StatKind::Moons : StatKind::Stars;
            }
            m_filter.diff = DiffFilter::All;
            this->setTitle(titleForFilter());
            rebuildFilterChips();
            rebuildLevelList();
        }

        void onDiffChip(CCObject* sender) {
            m_filter.diff = static_cast<DiffFilter>(sender->getTag());
            rebuildFilterChips();
            rebuildLevelList();
        }

        void onCycleSort(CCObject*) {
            if (m_sort == SortMode::StarsDesc) m_sort = SortMode::NameAsc;
            else if (m_sort == SortMode::NameAsc) m_sort = SortMode::IdAsc;
            else m_sort = SortMode::StarsDesc;
            rebuildFilterChips();
            rebuildLevelList();
        }

        void onOpenLevel(CCObject* sender) {
            auto* node = typeinfo_cast<CCNode*>(sender);
            if (!node) return;
            auto* lvl = typeinfo_cast<GJGameLevel*>(node->getUserObject("level"_spr));
            if (!lvl) return;

            GJGameLevel* target = lvl;
            int id = lvl->m_levelID.value();
            if (isMainLevel(lvl)) {
                if (auto* fullMain = LevelTools::getLevel(id, false)) {
                    target = fullMain;
                }
            }

            if (auto* scene = LevelInfoLayer::scene(target, false)) {
                CCDirector::sharedDirector()->pushScene(CCTransitionFade::create(0.4f, scene));
            }
        }

        void requestNextBatch(float) {
            if (!m_fetching) return;

            if (m_fetchCursor >= m_missingIDs.size()) {
                stopFetching();
                reloadDataAndUI();
                return;
            }

            constexpr size_t kBatchSize = 25;
            m_lastBatchStart = m_fetchCursor;
            size_t end = std::min(m_fetchCursor + kBatchSize, m_missingIDs.size());
            std::string idList;
            for (size_t i = m_fetchCursor; i < end; ++i) {
                if (!idList.empty()) idList += ',';
                idList += fmt::format("{}", m_missingIDs[i]);
            }
            m_fetchCursor = end;

            auto* glm = GameLevelManager::sharedState();
            if (!glm) {
                stopFetching();
                return;
            }

            auto* search = GJSearchObject::create(SearchType::MapPackOnClick, idList.c_str());
            if (!search) {
                stopFetching();
                return;
            }

            m_activeBatchKey = search->getKey();
            if (glm->m_levelManagerDelegate != this) {
                m_prevDelegate = glm->m_levelManagerDelegate;
                glm->m_levelManagerDelegate = this;
            }
            glm->getOnlineLevels(search);
            updateStatusText(m_allLevels.size());
        }

        void stopFetching() {
            this->unschedule(schedule_selector(BeatenLevelsPopup::requestNextBatch));
            m_fetching = false;
            m_retriedBatch = false;
            if (auto* glm = GameLevelManager::sharedState()) {
                if (glm->m_levelManagerDelegate == this) {
                    glm->m_levelManagerDelegate = m_prevDelegate;
                    m_prevDelegate = nullptr;
                }
            }
        }

        void onFetchMissing(CCObject*) {
            if (m_fetching || m_missingIDs.empty()) return;
            m_fetching = true;
            m_retriedBatch = false;
            m_fetchCursor = 0;
            requestNextBatch(0.f);
        }

        void loadLevelsFinished(CCArray* levels, char const* key) override {
            loadLevelsFinished(levels, key, 0);
        }

        void loadLevelsFinished(CCArray* levels, char const* key, int) override {
            if (!m_fetching) return;
            if (key && !m_activeBatchKey.empty() && m_activeBatchKey != key) return;

            m_retriedBatch = false;

            if (levels) {
                for (auto* lvl : CCArrayExt<GJGameLevel*>(levels)) {
                    if (lvl) {
                        fetchedLevelCache()[lvl->m_levelID.value()] = lvl;
                    }
                }
            }

            auto collected = collectOwnBeatenLevels();
            m_allLevels = std::move(collected.levels);
            rebuildLevelList();

            if (m_fetchCursor >= m_missingIDs.size()) {
                stopFetching();
                reloadDataAndUI();
                return;
            }

            this->scheduleOnce(schedule_selector(BeatenLevelsPopup::requestNextBatch), 1.85f);
        }

        void loadLevelsFailed(char const* key) override {
            loadLevelsFailed(key, 0);
        }

        void loadLevelsFailed(char const* key, int) override {
            if (!m_fetching) return;
            if (key && !m_activeBatchKey.empty() && m_activeBatchKey != key) return;

            if (!m_retriedBatch) {
                m_retriedBatch = true;
                m_fetchCursor = m_lastBatchStart;
                this->scheduleOnce(schedule_selector(BeatenLevelsPopup::requestNextBatch), 3.5f);
                return;
            }

            stopFetching();
            reloadDataAndUI();
            Notification::create("Level batch fetch paused (server rate limit)", NotificationIcon::Warning)->show();
        }

        void onExit() override {
            stopFetching();
            Popup::onExit();
        }

    public:
        static BeatenLevelsPopup* create(BeatenFilter filter) {
            auto* ret = new BeatenLevelsPopup();
            if (ret && ret->init(filter)) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }
    };

    CCMenuItemSpriteExtra* createBoxHitButton(CCSize size, CCObject* target, SEL_MenuHandler cb) {
        auto* hit = CCNode::create();
        hit->setContentSize(size);
        return CCMenuItemSpriteExtra::create(hit, target, cb);
    }

    bool rectsValid(CCNode* a) {
        return a && a->isVisible();
    }
}

class $modify(AVSInteractiveProfilePage, ProfilePage) {
    struct Fields {
        Ref<CCMenu> m_statLabelsMenu;
    };

    static void onModify(auto& self) {
        (void)self.setHookPriority("ProfilePage::loadPageFromUserInfo", Priority::Last);
    }

    void onStatInfo(CCObject* sender) {
        if (!kProfilePopupsEnabled) {
            g_openingOwnStatPopup = false;
            ProfilePage::onStatInfo(sender);
            return;
        }
        bool own = m_ownProfile;
        if (!own && m_score) {
            if (auto* am = GJAccountManager::get()) {
                own = am->m_accountID != 0 && m_score->m_accountID == am->m_accountID;
            }
        }
        g_openingOwnStatPopup = own;
        ProfilePage::onStatInfo(sender);
        g_openingOwnStatPopup = false;
    }

    void onStatNumberClicked(CCObject* sender) {
        if (!kProfilePopupsEnabled) return;
        int tag = sender->getTag();
        BeatenFilter filter;
        if (tag == 1) {
            filter.kind = StatKind::Stars;
            filter.mode = ModeFilter::Classic;
        } else if (tag == 2) {
            filter.kind = StatKind::Moons;
            filter.mode = ModeFilter::Platformer;
        } else {
            filter.kind = StatKind::Demons;
            filter.mode = ModeFilter::All;
        }
        if (auto* popup = BeatenLevelsPopup::create(filter)) {
            popup->show();
        }
    }

    void loadPageFromUserInfo(GJUserScore* score) {
        ProfilePage::loadPageFromUserInfo(score);

        if (!kProfilePopupsEnabled || !Mod::get()->getSettingValue<bool>("profile-level-popups")) return;
        if (!score || !m_mainLayer) return;

        bool own = m_ownProfile;
        if (!own) {
            if (auto* am = GJAccountManager::get()) {
                own = am->m_accountID != 0 && score->m_accountID == am->m_accountID;
            }
        }

        if (m_fields->m_statLabelsMenu) {
            m_fields->m_statLabelsMenu->removeFromParent();
            m_fields->m_statLabelsMenu = nullptr;
        }
        if (!own) return;

        auto* statsMenu = typeinfo_cast<CCMenu*>(m_mainLayer->getChildByID("stats-menu"));
        if (!statsMenu) return;

        auto* menu = CCMenu::create();
        menu->setID("avs-profile-stat-labels-menu"_spr);
        menu->setPosition({ 0.f, 0.f });
        m_mainLayer->addChild(menu, statsMenu->getZOrder() + 1);
        m_fields->m_statLabelsMenu = menu;

        auto addLabelHit = [&](char const* nodeID, int tag) {
            auto* container = statsMenu->getChildByID(nodeID);
            if (!container) return;

            auto box = container->boundingBox();
            CCPoint worldCenter = statsMenu->convertToWorldSpace({ box.getMidX(), box.getMidY() });
            CCPoint localCenter = m_mainLayer->convertToNodeSpace(worldCenter);
            CCSize hitSize{ std::max(18.f, box.size.width + 6.f), std::max(18.f, box.size.height + 6.f) };

            auto* btn = createBoxHitButton(hitSize, this, menu_selector(AVSInteractiveProfilePage::onStatNumberClicked));
            btn->setTag(tag);
            btn->setPosition(localCenter);
            menu->addChild(btn);
        };

        addLabelHit("stars-label-container", 1);
        addLabelHit("moons-label-container", 2);
        addLabelHit("demons-label-container", 3);

        geode::cocos::handleTouchPriority(this);
    }
};

class $modify(AVSInteractiveStarInfoPopup, StarInfoPopup) {
    struct Fields {
        bool m_platformer = false;
    };

    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("StarInfoPopup::init", "geode.node-ids");
    }

    void onDiffBoxClicked(CCObject* sender) {
        BeatenFilter filter;
        filter.kind = m_fields->m_platformer ? StatKind::Moons : StatKind::Stars;
        filter.mode = m_fields->m_platformer ? ModeFilter::Platformer : ModeFilter::Classic;
        filter.diff = static_cast<DiffFilter>(sender->getTag());
        if (auto* popup = BeatenLevelsPopup::create(filter)) {
            popup->show();
        }
    }

    void onViewAllClicked(CCObject*) {
        BeatenFilter filter;
        filter.kind = m_fields->m_platformer ? StatKind::Moons : StatKind::Stars;
        filter.mode = m_fields->m_platformer ? ModeFilter::Platformer : ModeFilter::Classic;
        filter.diff = DiffFilter::All;
        if (auto* popup = BeatenLevelsPopup::create(filter)) {
            popup->show();
        }
    }

    bool init(int a, int b, int c, int d, int e, int f, int daily, int gauntlet, int map, bool platformer) {
        if (!StarInfoPopup::init(a, b, c, d, e, f, daily, gauntlet, map, platformer)) return false;

        m_fields->m_platformer = platformer;
        if (!kProfilePopupsEnabled || !Mod::get()->getSettingValue<bool>("profile-level-popups") || !g_openingOwnStatPopup) return true;
        if (!m_mainLayer) return true;

        auto* hitMenu = CCMenu::create();
        hitMenu->setID("avs-star-diff-hit-menu"_spr);
        hitMenu->setPosition({ 0.f, 0.f });
        hitMenu->setTouchPriority(-600);
        m_mainLayer->addChild(hitMenu, 15);

        constexpr std::array<std::pair<char const*, DiffFilter>, 6> kBuckets = {{
            { "auto", DiffFilter::Auto },
            { "easy", DiffFilter::Easy },
            { "normal", DiffFilter::Normal },
            { "hard", DiffFilter::Hard },
            { "harder", DiffFilter::Harder },
            { "insane", DiffFilter::Insane }
        }};

        for (auto const& [prefix, diff] : kBuckets) {
            auto* spr = m_mainLayer->getChildByID(fmt::format("{}-sprite", prefix));
            auto* txt = m_mainLayer->getChildByID(fmt::format("{}-text", prefix));
            if (!rectsValid(spr) || !rectsValid(txt)) continue;

            auto b1 = spr->boundingBox();
            auto b2 = txt->boundingBox();
            float minX = std::min(b1.getMinX(), b2.getMinX()) - 4.f;
            float maxX = std::max(b1.getMaxX(), b2.getMaxX()) + 4.f;
            float minY = std::min(b1.getMinY(), b2.getMinY()) - 4.f;
            float maxY = std::max(b1.getMaxY(), b2.getMaxY()) + 4.f;

            auto* btn = createBoxHitButton(
                { maxX - minX, maxY - minY },
                this,
                menu_selector(AVSInteractiveStarInfoPopup::onDiffBoxClicked)
            );
            btn->setTag(static_cast<int>(diff));
            btn->setPosition({ (minX + maxX) * 0.5f, (minY + maxY) * 0.5f });
            hitMenu->addChild(btn);
        }

        if (auto* bottomLeft = typeinfo_cast<CCMenu*>(m_mainLayer->getChildByID("bottom-left-menu"))) {
            auto* viewAllSpr = ButtonSprite::create("View Levels", "goldFont.fnt", "GJ_button_01.png", 0.8f);
            auto* viewAllBtn = CCMenuItemSpriteExtra::create(
                viewAllSpr,
                this,
                menu_selector(AVSInteractiveStarInfoPopup::onViewAllClicked)
            );
            viewAllBtn->setID("avs-view-all-stars-btn"_spr);
            bottomLeft->addChild(viewAllBtn);
            bottomLeft->updateLayout();
        }

        return true;
    }
};

class $modify(AVSInteractiveDemonInfoPopup, DemonInfoPopup) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("DemonInfoPopup::init", "geode.node-ids");
    }

    void openWith(ModeFilter mode, DiffFilter diff) {
        BeatenFilter filter;
        filter.kind = StatKind::Demons;
        filter.mode = mode;
        filter.diff = diff;
        if (auto* popup = BeatenLevelsPopup::create(filter)) {
            popup->show();
        }
    }

    void onAllModeDiffClicked(CCObject* sender) {
        openWith(ModeFilter::All, static_cast<DiffFilter>(sender->getTag()));
    }

    void onClassicDiffClicked(CCObject* sender) {
        openWith(ModeFilter::Classic, static_cast<DiffFilter>(sender->getTag()));
    }

    void onPlatformerDiffClicked(CCObject* sender) {
        openWith(ModeFilter::Platformer, static_cast<DiffFilter>(sender->getTag()));
    }

    void onViewAllClicked(CCObject*) {
        openWith(ModeFilter::All, DiffFilter::All);
    }

    bool init(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int weekly, int gauntlet) {
        if (!DemonInfoPopup::init(a, b, c, d, e, f, g, h, i, j, weekly, gauntlet)) return false;

        if (!kProfilePopupsEnabled || !Mod::get()->getSettingValue<bool>("profile-level-popups") || !g_openingOwnStatPopup) return true;
        if (!m_mainLayer) return true;

        auto* hitMenu = CCMenu::create();
        hitMenu->setID("avs-demon-diff-hit-menu"_spr);
        hitMenu->setPosition({ 0.f, 0.f });
        hitMenu->setTouchPriority(-600);
        m_mainLayer->addChild(hitMenu, 15);

        constexpr std::array<std::pair<char const*, DiffFilter>, 5> kBuckets = {{
            { "easy", DiffFilter::DemonEasy },
            { "medium", DiffFilter::DemonMedium },
            { "hard", DiffFilter::DemonHard },
            { "insane", DiffFilter::DemonInsane },
            { "extreme", DiffFilter::DemonExtreme }
        }};

        auto addNodeHit = [&](CCNode* target, DiffFilter diff, SEL_MenuHandler cb) {
            if (!rectsValid(target)) return;
            auto b = target->boundingBox();
            CCSize sz{ std::max(22.f, b.size.width + 8.f), std::max(18.f, b.size.height + 6.f) };
            auto* btn = createBoxHitButton(sz, this, cb);
            btn->setTag(static_cast<int>(diff));
            btn->setPosition({ b.getMidX(), b.getMidY() });
            hitMenu->addChild(btn);
        };

        for (auto const& [prefix, diff] : kBuckets) {
            addNodeHit(m_mainLayer->getChildByID(fmt::format("{}-sprite", prefix)), diff, menu_selector(AVSInteractiveDemonInfoPopup::onAllModeDiffClicked));
            addNodeHit(m_mainLayer->getChildByID(fmt::format("{}-classic", prefix)), diff, menu_selector(AVSInteractiveDemonInfoPopup::onClassicDiffClicked));
            addNodeHit(m_mainLayer->getChildByID(fmt::format("{}-platformer", prefix)), diff, menu_selector(AVSInteractiveDemonInfoPopup::onPlatformerDiffClicked));
        }

        if (auto* bottomLeft = typeinfo_cast<CCMenu*>(m_mainLayer->getChildByID("bottom-left-menu"))) {
            auto* viewAllSpr = ButtonSprite::create("View Levels", "goldFont.fnt", "GJ_button_01.png", 0.8f);
            auto* viewAllBtn = CCMenuItemSpriteExtra::create(
                viewAllSpr,
                this,
                menu_selector(AVSInteractiveDemonInfoPopup::onViewAllClicked)
            );
            viewAllBtn->setID("avs-view-all-demons-btn"_spr);
            bottomLeft->addChild(viewAllBtn);
            bottomLeft->updateLayout();
        }

        return true;
    }
};

$on_mod(Loaded) {
    auto* mod = Mod::get();
    mod->setSavedValue("profile-popups-available", false);
    mod->setSettingValue("profile-level-popups", false);
}
