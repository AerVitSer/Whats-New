#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <algorithm>
#include <string>

using namespace geode::prelude;

namespace {
    constexpr auto kOverlayId = "avs-aspect-ratio-overlay"_spr;

    class AspectRatioOverlay : public CCNode {
    public:
        static AspectRatioOverlay* create() {
            auto* ret = new AspectRatioOverlay();
            if (ret && ret->init()) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }

        bool init() override {
            if (!CCNode::init()) return false;
            this->setAnchorPoint({ 0.f, 0.f });
            this->setPosition({ 0.f, 0.f });
            return true;
        }

        void applyMode(std::string const& mode) {
            this->removeAllChildrenWithCleanup(true);

            float targetRatio = 0.f;
            if (mode == "16:9") {
                targetRatio = 16.f / 9.f;
            } else if (mode == "4:3") {
                targetRatio = 4.f / 3.f;
            }

            if (targetRatio <= 0.f) {
                this->setVisible(false);
                return;
            }

            auto winSize = CCDirector::get()->getWinSize();
            if (winSize.height <= 0.f || winSize.width <= 0.f) {
                this->setVisible(false);
                return;
            }

            float winRatio = winSize.width / winSize.height;
            if (std::abs(winRatio - targetRatio) < 0.002f) {
                this->setVisible(false);
                return;
            }

            this->setVisible(true);

            auto addBar = [this](CCPoint pos, CCSize size) {
                auto* bar = CCLayerColor::create({ 0, 0, 0, 255 }, size.width, size.height);
                bar->setTouchEnabled(false);
                bar->ignoreAnchorPointForPosition(false);
                bar->setAnchorPoint({ 0.f, 0.f });
                bar->setPosition(pos);
                this->addChild(bar);
            };

            if (winRatio > targetRatio) {
                float targetW = winSize.height * targetRatio;
                float barW = (winSize.width - targetW) * 0.5f;
                addBar({ 0.f, 0.f }, { barW, winSize.height });
                addBar({ winSize.width - barW, 0.f }, { barW, winSize.height });
            } else {
                float targetH = winSize.width / targetRatio;
                float barH = (winSize.height - targetH) * 0.5f;
                addBar({ 0.f, 0.f }, { winSize.width, barH });
                addBar({ 0.f, winSize.height - barH }, { winSize.width, barH });
            }
        }
    };

    void refreshPlayLayerRatio(std::string const& mode) {
        auto* pl = PlayLayer::get();
        if (!pl) return;

        if (auto* overlay = typeinfo_cast<AspectRatioOverlay*>(pl->getChildByID(kOverlayId))) {
            overlay->applyMode(mode);
        }
    }
}

class $modify(AVSAspectPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        if (!PlayLayer::init(level, useReplay, dontCreateObjects)) return false;

        int z = 99;
        if (m_uiLayer) {
            z = std::max(1, m_uiLayer->getZOrder() - 1);
        }

        auto* overlay = AspectRatioOverlay::create();
        overlay->setID(kOverlayId);
        overlay->applyMode(Mod::get()->getSettingValue<std::string>("aspect-ratio-lock"));
        this->addChild(overlay, z);

        return true;
    }
};

$on_mod(Loaded) {
    geode::listenForSettingChanges<std::string>("aspect-ratio-lock", [](std::string value) {
        refreshPlayLayerRatio(value);
    });
}