#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/GJGarageLayer.hpp>
#include <Geode/modify/CharacterColorPage.hpp>
#include <Geode/modify/GameManager.hpp>
#include <Geode/utils/NodeIDs.hpp>
#include <cctype>

#include "UnlockTracker.hpp"

using namespace geode::prelude;
using namespace whatsnew;

namespace {
    constexpr auto kNewBadgeId = "whats-new-badge"_spr;
    constexpr auto kRedDotId = "whats-new-dot"_spr;
    constexpr auto kItemKeyObj = "whats-new-item-key"_spr;
    constexpr auto kClearBtnId = "clear-new-button"_spr;

    bool isViewPageMode() {
        return Mod::get()->getSettingValue<std::string>("clear-mode") != "Equip Item";
    }

    CCSprite* createNewBadge(float scale) {
        auto spr = CCSprite::create("new-badge.png"_spr);
        if (!spr) return nullptr;

        spr->setID(kNewBadgeId);
        spr->setRotation(-30.f);
        spr->setScale(scale);
        spr->setZOrder(50);

        if (Mod::get()->getSettingValue<bool>("animate-badges")) {
            auto seq = CCSequence::create(
                CCEaseSineInOut::create(CCScaleTo::create(0.75f, scale * 1.12f)),
                CCEaseSineInOut::create(CCScaleTo::create(0.75f, scale)),
                nullptr
            );
            spr->runAction(CCRepeatForever::create(seq));
        }

        return spr;
    }

    void setRedDot(CCNode* parent, bool visible, float scale, CCPoint offset = { 3.f, 3.f }) {
        if (!parent) return;

        auto existing = parent->getChildByID(kRedDotId);
        if (!visible) {
            if (existing) existing->removeFromParent();
            return;
        }

        if (existing) return;

        auto dot = CCSprite::create("red-dot.png"_spr);
        if (!dot) return;

        dot->setID(kRedDotId);
        dot->setScale(scale);
        dot->setZOrder(50);

        auto size = parent->getContentSize();
        dot->setPosition({ size.width - offset.x, size.height - offset.y });
        parent->addChild(dot);
    }

    void attachBadgeToButton(CCNode* btn, std::string const& category, int id, float scale, CCPoint posOffset) {
        if (!btn) return;

        btn->setUserObject(kItemKeyObj, CCString::create(UnlockTracker::makeItemKey(category, id)));

        if (auto old = btn->getChildByID(kNewBadgeId)) {
            old->removeFromParent();
        }

        if (!UnlockTracker::get().isUnseen(category, id)) {
            return;
        }

        if (auto badge = createNewBadge(scale)) {
            auto size = btn->getContentSize();
            badge->setPosition({ posOffset.x, size.height - posOffset.y });
            btn->addChild(badge);
        }

        if (isViewPageMode()) {
            UnlockTracker::get().queueViewed(category, id);
        }
    }

    void removeBadgeFromButton(CCNode* btn) {
        if (!btn) return;
        if (auto badge = btn->getChildByID(kNewBadgeId)) {
            badge->removeFromParent();
        }
    }

    void decorateListButtonBar(ListButtonBar* bar, std::string const& category) {
        if (!bar || !bar->m_pages) return;

        for (auto* pageNode : CCArrayExt<CCNode*>(bar->m_pages)) {
            auto* menu = pageNode->getChildByType<CCMenu>(0);
            if (!menu) continue;

            for (auto* child : CCArrayExt<CCNode*>(menu->getChildren())) {
                auto* btn = typeinfo_cast<CCMenuItemSpriteExtra*>(child);
                if (!btn) continue;

                int id = btn->getTag();
                if (id <= 0) continue;

                attachBadgeToButton(btn, category, id, 0.56f, { 5.f, 5.f });
            }
        }
    }

    void clearBadgesInListButtonBar(ListButtonBar* bar) {
        if (!bar || !bar->m_pages) return;

        for (auto* pageNode : CCArrayExt<CCNode*>(bar->m_pages)) {
            auto* menu = pageNode->getChildByType<CCMenu>(0);
            if (!menu) continue;

            for (auto* child : CCArrayExt<CCNode*>(menu->getChildren())) {
                removeBadgeFromButton(child);
            }
        }
    }

    CCNode* createClearButtonSprite() {
        auto spr = CCSprite::create("clear-new.png"_spr);
        if (!spr) {
            return CircleButtonSprite::createWithSpriteFrameName(
                "GJ_deleteIcon_001.png", 1.f, CircleBaseColor::Gray, CircleBaseSize::Small
            );
        }

        constexpr float kWidth = 195.f;
        constexpr float kHeight = 202.f;
        constexpr float kCenterX = 94.f;
        constexpr float kCenterYFromTop = 94.f;
        constexpr float kScale = 0.72f;

        spr->setScale(kScale);
        spr->setAnchorPoint({ kCenterX / kWidth, (kHeight - kCenterYFromTop) / kHeight });

        float circlePt = (188.f / 4.f) * kScale;
        auto container = CCNode::create();
        container->setContentSize({ circlePt, circlePt });
        spr->setPosition(container->getContentSize() / 2.f);
        container->addChild(spr);

        return container;
    }
}

class $modify(WNGameManager, GameManager) {
    void dataLoaded(DS_Dictionary* dict) {
        GameManager::dataLoaded(dict);
        UnlockTracker::get().resetLoadedState();
        UnlockTracker::get().scanForNewUnlocks();
    }

    void completedAchievement(std::string key) {
        GameManager::completedAchievement(key);
        UnlockTracker::get().scanForNewUnlocks();
    }
};

class $modify(WNMenuLayer, MenuLayer) {
    void refreshMenuDot() {
        bool show = Mod::get()->getSettingValue<bool>("show-menu-dot")
            && UnlockTracker::get().hasAnyUnseen();

        if (auto* mainMenu = this->getChildByID("main-menu")) {
            if (auto* iconBtn = mainMenu->getChildByID("icon-kit-button")) {
                setRedDot(iconBtn, show, 0.72f, { 7.f, 7.f });
            }
        }
    }

    bool init() {
        if (!MenuLayer::init()) return false;

        UnlockTracker::get().scanForNewUnlocks();
        refreshMenuDot();
        return true;
    }

    void onEnter() {
        MenuLayer::onEnter();
        UnlockTracker::get().scanForNewUnlocks();
        refreshMenuDot();
    }
};

class $modify(WNGarageLayer, GJGarageLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPre("GJGarageLayer::init", "geode.node-ids");
        (void)self.setHookPriorityAfterPre("GJGarageLayer::setupPage", "geode.node-ids");
    }

    void flushCurrentGaragePage() {
        if (isViewPageMode()) {
            UnlockTracker::get().flushViewedQueue();
        } else {
            UnlockTracker::get().clearViewedQueue();
        }
    }

    void refreshDots() {
        bool showDots = Mod::get()->getSettingValue<bool>("show-tab-dots");
        auto& tracker = UnlockTracker::get();

        if (auto* catMenu = this->getChildByID("category-menu")) {
            constexpr std::array<std::pair<const char*, IconType>, 11> kTabs = {{
                { "cube-button", IconType::Cube },
                { "ship-button", IconType::Ship },
                { "ball-button", IconType::Ball },
                { "ufo-button", IconType::Ufo },
                { "wave-button", IconType::Wave },
                { "robot-button", IconType::Robot },
                { "spider-button", IconType::Spider },
                { "swing-button", IconType::Swing },
                { "jetpack-button", IconType::Jetpack },
                { "trail-button", IconType::Special },
                { "death-effect-button", IconType::DeathEffect }
            }};

            for (auto const& [btnId, iconType] : kTabs) {
                if (auto* btn = catMenu->getChildByID(btnId)) {
                    setRedDot(btn, showDots && tracker.hasUnseenForGarageTab(iconType), 0.45f, { 3.f, 3.f });
                }
            }
        }

        if (auto* shardsMenu = this->getChildByID("shards-menu")) {
            if (auto* colorBtn = shardsMenu->getChildByID("color-button")) {
                setRedDot(colorBtn, showDots && tracker.hasUnseenAnyColor(), 0.56f, { 5.f, 5.f });
            }
        } else if (auto* topLeftMenu = this->getChildByID("top-left-menu")) {
            if (auto* colorBtn = topLeftMenu->getChildByID("color-button")) {
                setRedDot(colorBtn, showDots && tracker.hasUnseenAnyColor(), 0.56f, { 5.f, 5.f });
            }
        }

        if (m_pageButtons) {
            for (auto* obj : CCArrayExt<CCNode*>(m_pageButtons)) {
                int pageIdx = obj->getTag();
                bool hasUnseenPage = showDots && tracker.hasUnseenOnGaragePage(m_iconType, pageIdx);
                setRedDot(obj, hasUnseenPage, 0.30f, { 1.f, 1.f });
            }
        }
    }

    void clearAllDisplayedBadges() {
        if (m_iconSelection) {
            clearBadgesInListButtonBar(m_iconSelection);
            if (auto* shipFireBar = m_iconSelection->getChildByType<ListButtonBar>(0)) {
                clearBadgesInListButtonBar(shipFireBar);
            }
            if (auto* animMenu = typeinfo_cast<CCMenu*>(m_iconSelection->getChildByTag(1000))) {
                for (auto* child : CCArrayExt<CCNode*>(animMenu->getChildren())) {
                    removeBadgeFromButton(child);
                }
            }
        }
    }

    void performClearAll() {
        UnlockTracker::get().clearAllUnseen();
        clearAllDisplayedBadges();
        refreshDots();
        Notification::create("Cleared all New! badges", NotificationIcon::Success)->show();
    }

    void onClearNewClicked(CCObject*) {
        if (!UnlockTracker::get().hasAnyUnseen()) {
            Notification::create("No New! badges to clear", NotificationIcon::Info)->show();
            return;
        }

        if (Mod::get()->getSettingValue<bool>("confirm-clear-all")) {
            geode::createQuickPopup(
                "Clear New!",
                "Clear all <cy>New!</c> badges and red indicator dots?",
                "Cancel", "Clear All",
                [self = WeakRef(this)](auto*, bool btn2) {
                    if (btn2) {
                        if (auto locked = self.lock()) {
                            locked->performClearAll();
                        }
                    }
                }
            );
        } else {
            performClearAll();
        }
    }

    bool init() {
        UnlockTracker::get().scanForNewUnlocks();
        UnlockTracker::get().clearViewedQueue();

        if (!GJGarageLayer::init()) return false;

        NodeIDs::provideFor(this);

        if (auto* clearSpr = createClearButtonSprite()) {
            auto* clearBtn = CCMenuItemSpriteExtra::create(
                clearSpr,
                this,
                menu_selector(WNGarageLayer::onClearNewClicked)
            );
            clearBtn->setID(kClearBtnId);

            if (auto* shardsMenu = this->getChildByID("shards-menu")) {
                shardsMenu->addChild(clearBtn);
                shardsMenu->updateLayout();
            } else if (auto* topLeftMenu = this->getChildByID("top-left-menu")) {
                topLeftMenu->addChild(clearBtn);
                topLeftMenu->updateLayout();
            }
        }

        refreshDots();
        return true;
    }

    void setupPage(int page, IconType type) {
        if (isViewPageMode()) {
            UnlockTracker::get().flushViewedQueue();
        }

        GJGarageLayer::setupPage(page, type);

        if (type != IconType::Special && m_iconSelection) {
            decorateListButtonBar(m_iconSelection, UnlockTracker::categoryKey(type));
        }

        refreshDots();
    }

    void setupSpecialPage() {
        if (isViewPageMode()) {
            UnlockTracker::get().flushViewedQueue();
        }

        GJGarageLayer::setupSpecialPage();

        if (m_iconSelection) {
            decorateListButtonBar(m_iconSelection, "trail");

            if (auto* shipFireBar = m_iconSelection->getChildByType<ListButtonBar>(0)) {
                decorateListButtonBar(shipFireBar, "shipfire");
            }

            if (auto* animMenu = typeinfo_cast<CCMenu*>(m_iconSelection->getChildByTag(1000))) {
                for (auto* child : CCArrayExt<CCNode*>(animMenu->getChildren())) {
                    if (auto* btn = typeinfo_cast<CCMenuItemSpriteExtra*>(child)) {
                        int id = btn->getTag();
                        if (id >= 18 && id <= 20) {
                            attachBadgeToButton(btn, "item", id, 0.56f, { 5.f, 5.f });
                        }
                    }
                }
            }
        }

        refreshDots();
    }

    void handleItemClicked(CCObject* sender) {
        if (isViewPageMode()) return;

        auto* node = typeinfo_cast<CCNode*>(sender);
        if (!node) return;

        auto* keyObj = typeinfo_cast<CCString*>(node->getUserObject(kItemKeyObj));
        if (!keyObj) return;

        std::string cat;
        int id = 0;
        if (!UnlockTracker::parseItemKey(keyObj->getCString(), cat, id)) return;

        if (UnlockTracker::get().isUnseen(cat, id)) {
            UnlockTracker::get().markSeen(cat, id);
            removeBadgeFromButton(node);
            refreshDots();
        }
    }

    void onSelect(CCObject* sender) {
        GJGarageLayer::onSelect(sender);
        handleItemClicked(sender);
    }

    void onToggleItem(CCObject* sender) {
        GJGarageLayer::onToggleItem(sender);
        handleItemClicked(sender);
    }

    void onPaint(CCObject* sender) {
        if (isViewPageMode()) {
            UnlockTracker::get().flushViewedQueue();
            refreshDots();
        }
        GJGarageLayer::onPaint(sender);
    }

    void onBack(CCObject* sender) {
        flushCurrentGaragePage();
        GJGarageLayer::onBack(sender);
    }

    void keyBackClicked() {
        flushCurrentGaragePage();
        GJGarageLayer::keyBackClicked();
    }

    void onExit() {
        flushCurrentGaragePage();
        GJGarageLayer::onExit();
    }
};

class $modify(WNColorPage, CharacterColorPage) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPre("CharacterColorPage::init", "geode.node-ids");
    }

    std::string activeUnlockCategory() const {
        return m_colorMode == 0 ? "col1" : "col2";
    }

    void refreshGarageDots() {
        if (auto* scene = CCDirector::get()->getRunningScene()) {
            if (auto* garage = scene->getChildByType<GJGarageLayer>(0)) {
                static_cast<WNGarageLayer*>(garage)->refreshDots();
                return;
            }
        }
        if (auto* parent = this->getParent()) {
            if (auto* garage = parent->getChildByType<GJGarageLayer>(0)) {
                static_cast<WNGarageLayer*>(garage)->refreshDots();
            }
        }
    }

    void flushCurrentColorPage() {
        if (isViewPageMode()) {
            UnlockTracker::get().flushViewedQueue();
        } else {
            UnlockTracker::get().clearViewedQueue();
        }
        refreshGarageDots();
    }

    void refreshColorPageUI() {
        auto* colorsLayer = this->getChildByID("colors-layer");
        if (!colorsLayer) return;

        auto* buttonsMenu = typeinfo_cast<CCMenu*>(colorsLayer->getChildByID("buttons-menu"));
        if (!buttonsMenu) return;

        bool showDots = Mod::get()->getSettingValue<bool>("show-tab-dots");
        auto& tracker = UnlockTracker::get();

        if (auto* col1Btn = buttonsMenu->getChildByID("col1-button")) {
            setRedDot(col1Btn, showDots && tracker.hasUnseenInCategory("col1"), 0.45f, { 3.f, 3.f });
        }
        if (auto* col2Btn = buttonsMenu->getChildByID("col2-button")) {
            setRedDot(col2Btn, showDots && tracker.hasUnseenInCategory("col2"), 0.45f, { 3.f, 3.f });
        }

        auto cat = activeUnlockCategory();
        for (auto* child : CCArrayExt<CCNode*>(buttonsMenu->getChildren())) {
            auto idStr = child->getID();
            if (idStr.empty() || !std::isdigit(static_cast<unsigned char>(idStr[0]))) {
                continue;
            }
            int colorId = child->getTag();
            attachBadgeToButton(child, cat, colorId, 0.42f, { 3.f, 3.f });
        }
    }

    bool init() {
        UnlockTracker::get().scanForNewUnlocks();
        if (!CharacterColorPage::init()) return false;

        NodeIDs::provideFor(this);
        refreshColorPageUI();
        return true;
    }

    void updateColorMode(int mode) {
        if (isViewPageMode()) {
            UnlockTracker::get().flushViewedQueue();
        }

        CharacterColorPage::updateColorMode(mode);
        refreshColorPageUI();
    }

    void onPlayerColor(CCObject* sender) {
        CharacterColorPage::onPlayerColor(sender);

        if (isViewPageMode()) return;

        auto* node = typeinfo_cast<CCNode*>(sender);
        if (!node) return;

        auto cat = activeUnlockCategory();
        int colorId = node->getTag();

        if (UnlockTracker::get().isUnseen(cat, colorId)) {
            UnlockTracker::get().markSeen(cat, colorId);
            removeBadgeFromButton(node);
            refreshColorPageUI();
        }
    }

    void onClose(CCObject* sender) {
        flushCurrentColorPage();
        CharacterColorPage::onClose(sender);
    }

    void keyBackClicked() {
        flushCurrentColorPage();
        CharacterColorPage::keyBackClicked();
    }

    void onExit() {
        flushCurrentColorPage();
        CharacterColorPage::onExit();
    }
};