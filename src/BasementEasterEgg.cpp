#include <Geode/Geode.hpp>
#include <Geode/modify/SecretLayer3.hpp>
#include <Geode/utils/NodeIDs.hpp>

using namespace geode::prelude;

namespace {
    void addSleepZs(CCNode* parent, CCPoint origin) {
        constexpr std::array<float, 3> kDelays = { 0.f, 0.8f, 1.6f };
        for (size_t i = 0; i < kDelays.size(); ++i) {
            auto* zLabel = CCLabelBMFont::create(i % 2 == 0 ? "Z" : "z", "bigFont.fnt");
            if (!zLabel) continue;

            zLabel->setID(fmt::format("remi-sleep-z-{}", i));
            zLabel->setColor({ 195, 225, 255 });
            zLabel->setOpacity(0);
            zLabel->setScale(0.2f);
            zLabel->setPosition(origin);
            parent->addChild(zLabel, 5);

            auto* floatSeq = CCSequence::create(
                CCPlace::create(origin),
                CCScaleTo::create(0.f, 0.2f),
                CCFadeTo::create(0.15f, 220),
                CCSpawn::create(
                    CCMoveBy::create(2.1f, { 12.f + static_cast<float>(i) * 3.f, 32.f }),
                    CCScaleTo::create(2.1f, 0.42f),
                    CCSequence::create(
                        CCDelayTime::create(0.9f),
                        CCFadeTo::create(1.2f, 0),
                        nullptr
                    ),
                    nullptr
                ),
                nullptr
            );

            zLabel->runAction(CCSequence::create(
                CCDelayTime::create(kDelays[i]),
                CCRepeatForever::create(floatSeq),
                nullptr
            ));
        }
    }

    CCNode* createDreamBubble() {
        auto* bubbleContainer = CCNode::create();
        bubbleContainer->setID("remi-dream-bubble"_spr);

        auto* dotSmall = CCSprite::create("dream-dot.png"_spr);
        if (dotSmall) {
            dotSmall->setID("remi-dream-dot-small"_spr);
            dotSmall->setScale(0.24f);
            dotSmall->setPosition({ 20.f, 26.f });
            dotSmall->runAction(CCRepeatForever::create(CCSequence::create(
                CCEaseSineInOut::create(CCSpawn::create(
                    CCScaleTo::create(0.85f, 0.28f),
                    CCMoveBy::create(0.85f, { 0.f, 2.f }),
                    nullptr
                )),
                CCEaseSineInOut::create(CCSpawn::create(
                    CCScaleTo::create(0.85f, 0.24f),
                    CCMoveBy::create(0.85f, { 0.f, -2.f }),
                    nullptr
                )),
                nullptr
            )));
            bubbleContainer->addChild(dotSmall, 1);
        }

        auto* dotMedium = CCSprite::create("dream-dot.png"_spr);
        if (dotMedium) {
            dotMedium->setID("remi-dream-dot-medium"_spr);
            dotMedium->setScale(0.38f);
            dotMedium->setPosition({ 30.f, 39.f });
            dotMedium->runAction(CCSequence::create(
                CCDelayTime::create(0.35f),
                CCRepeatForever::create(CCSequence::create(
                    CCEaseSineInOut::create(CCSpawn::create(
                        CCScaleTo::create(0.85f, 0.44f),
                        CCMoveBy::create(0.85f, { 0.f, 2.5f }),
                        nullptr
                    )),
                    CCEaseSineInOut::create(CCSpawn::create(
                        CCScaleTo::create(0.85f, 0.38f),
                        CCMoveBy::create(0.85f, { 0.f, -2.5f }),
                        nullptr
                    )),
                    nullptr
                )),
                nullptr
            ));
            bubbleContainer->addChild(dotMedium, 2);
        }

        auto* mainCloud = CCNode::create();
        mainCloud->setID("remi-dream-cloud-node"_spr);
        mainCloud->setPosition({ 58.f, 68.f });
        bubbleContainer->addChild(mainCloud, 3);

        auto* cloudSpr = CCSprite::create("dream-bubble.png"_spr);
        if (cloudSpr) {
            cloudSpr->setID("remi-dream-cloud-sprite"_spr);
            cloudSpr->setScale(0.65f);
            mainCloud->addChild(cloudSpr, 1);
        }

        auto* memeSpr = CCSprite::create("galric-bred.png"_spr);
        if (memeSpr) {
            memeSpr->setID("remi-galric-bred"_spr);
            memeSpr->setScale(0.45f);
            memeSpr->setPosition({ 0.f, 2.f });
            memeSpr->runAction(CCRepeatForever::create(CCSequence::create(
                CCEaseSineInOut::create(CCSpawn::create(
                    CCRotateTo::create(1.1f, 4.f),
                    CCScaleTo::create(1.1f, 0.48f),
                    nullptr
                )),
                CCEaseSineInOut::create(CCSpawn::create(
                    CCRotateTo::create(1.1f, -4.f),
                    CCScaleTo::create(1.1f, 0.45f),
                    nullptr
                )),
                nullptr
            )));
            mainCloud->addChild(memeSpr, 2);
        }

        mainCloud->runAction(CCRepeatForever::create(CCSequence::create(
            CCEaseSineInOut::create(CCSpawn::create(
                CCMoveBy::create(1.4f, { 0.f, 4.f }),
                CCScaleTo::create(1.4f, 1.04f),
                nullptr
            )),
            CCEaseSineInOut::create(CCSpawn::create(
                CCMoveBy::create(1.4f, { 0.f, -4.f }),
                CCScaleTo::create(1.4f, 0.97f),
                nullptr
            )),
            nullptr
        )));

        return bubbleContainer;
    }
}

class $modify(AVSBasementLayer, SecretLayer3) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("SecretLayer3::init", "geode.node-ids");
    }

    bool init() {
        if (!SecretLayer3::init()) return false;

        if (!Mod::get()->getSettingValue<bool>("basement-easter-egg")) return true;
        if (!GameManager::sharedState()->getUGV("13")) return true;

        auto winSize = CCDirector::get()->getWinSize();
        CCPoint cellPos = { winSize.width / 2.f, winSize.height / 2.f - 36.f };
        int cellZ = 5;

        auto* barsBase = this->getChildByID("bars-base");
        auto* bars = this->getChildByID("bars");
        auto* monster = this->getChildByID("monster");
        auto* cave = this->getChildByID("cave");

        if (barsBase && (barsBase->getPositionX() > 1.f || barsBase->getPositionY() > 1.f)) {
            cellPos = barsBase->getPosition() + CCPoint{ 0.f, 20.f };
        } else if (monster && (monster->getPositionX() > 1.f || monster->getPositionY() > 1.f)) {
            cellPos = monster->getPosition() + CCPoint{ 0.f, -10.f };
        } else if (bars && (bars->getPositionX() > 1.f || bars->getPositionY() > 1.f)) {
            cellPos = bars->getPosition();
        } else if (cave) {
            cellPos = cave->getPosition() + CCPoint{ 0.f, -20.f };
        }

        if (monster) {
            cellZ = monster->getZOrder();
        } else if (bars) {
            cellZ = bars->getZOrder() + 1;
        }

        auto* eggRoot = CCNode::create();
        eggRoot->setID("remi-basement-egg"_spr);
        eggRoot->setPosition(cellPos);
        this->addChild(eggRoot, cellZ);

        if (auto* remiSpr = CCSprite::create("remi-nap.png"_spr)) {
            constexpr float kRemiScale = 0.65f;
            remiSpr->setID("remi-nap-sprite"_spr);
            remiSpr->setScale(kRemiScale);
            remiSpr->setAnchorPoint({ 0.5f, 0.f });
            remiSpr->setPosition({ 0.f, -12.f });
            remiSpr->runAction(CCRepeatForever::create(CCSequence::create(
                CCEaseSineInOut::create(CCScaleTo::create(1.5f, kRemiScale * 1.03f, kRemiScale * 0.96f)),
                CCEaseSineInOut::create(CCScaleTo::create(1.5f, kRemiScale, kRemiScale)),
                nullptr
            )));
            eggRoot->addChild(remiSpr, 1);
        }

        addSleepZs(eggRoot, { 12.f, 16.f });
        eggRoot->addChild(createDreamBubble(), 2);

        return true;
    }
};