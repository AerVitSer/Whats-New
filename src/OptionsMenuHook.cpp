#include <Geode/Geode.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/OptionsLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>

using namespace geode::prelude;

namespace {
    CCNode* createAVSButtonSprite(float scale) {
        auto* spr = CircleButtonSprite::createWithSpriteFrameName(
            "GJ_sSettingsIcon_001.png",
            1.f,
            CircleBaseColor::Cyan,
            CircleBaseSize::Small
        );
        if (spr) {
            spr->setScale(scale);
        }
        return spr;
    }
}

class $modify(AVSPauseSettingsLayer, PauseLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("PauseLayer::customSetup", "geode.node-ids");
    }

    void onOpenAVSSettings(CCObject*) {
        geode::openSettingsPopup(Mod::get());
    }

    void customSetup() {
        PauseLayer::customSetup();

        auto* mainLayer = this->getChildByID("main-layer");
        if (!mainLayer) mainLayer = this;

        auto* rightMenu = typeinfo_cast<CCMenu*>(mainLayer->getChildByID("right-button-menu"));
        if (!rightMenu) return;
        if (rightMenu->getChildByID("avs-qol-settings-btn"_spr)) return;

        auto* btnSpr = createAVSButtonSprite(0.85f);
        if (!btnSpr) return;

        auto* btn = CCMenuItemSpriteExtra::create(
            btnSpr,
            this,
            menu_selector(AVSPauseSettingsLayer::onOpenAVSSettings)
        );
        btn->setID("avs-qol-settings-btn"_spr);
        rightMenu->addChild(btn);
        rightMenu->updateLayout();
    }
};

class $modify(AVSStandardOptionsLayer, OptionsLayer) {
    void onOpenAVSSettings(CCObject*) {
        geode::openSettingsPopup(Mod::get());
    }

    void customSetup() {
        OptionsLayer::customSetup();

        if (!m_mainLayer) return;
        if (m_mainLayer->getChildByID("avs-qol-options-menu"_spr)) return;

        auto winSize = CCDirector::get()->getWinSize();
        auto* menu = CCMenu::create();
        menu->setID("avs-qol-options-menu"_spr);
        menu->setPosition({ winSize.width - 54.f, 34.f });
        m_mainLayer->addChild(menu, 20);

        auto* btnSpr = ButtonSprite::create("AVS QoL", "goldFont.fnt", "GJ_button_05.png", 0.8f);
        if (!btnSpr) return;
        btnSpr->setScale(0.62f);

        auto* btn = CCMenuItemSpriteExtra::create(
            btnSpr,
            this,
            menu_selector(AVSStandardOptionsLayer::onOpenAVSSettings)
        );
        btn->setID("avs-qol-options-btn"_spr);
        menu->addChild(btn);
    }
};
