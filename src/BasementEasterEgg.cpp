#include <Geode/Geode.hpp>
#include <Geode/modify/SecretLayer3.hpp>
#include <Geode/utils/NodeIDs.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>

using namespace geode::prelude;

namespace {
    constexpr double kWindowSeconds = 1.0;
    constexpr double kMinSpacingSeconds = 0.04;
    constexpr size_t kMaxStartsPerSecond = 5;

    struct RemiSqueakAudio {
        FMOD::Sound* sound = nullptr;
        FMOD::ChannelGroup* group = nullptr;
        FMOD::DSP* limiter = nullptr;
        std::deque<double> recentStarts;

        static RemiSqueakAudio& get() {
            static RemiSqueakAudio instance;
            return instance;
        }

        void ensureGroup(FMOD::System* sys) {
            if (!sys || group) return;
            if (sys->createChannelGroup("AVS_RemiSqueak", &group) == FMOD_OK && group) {
                FMOD::ChannelGroup* master = nullptr;
                if (sys->getMasterChannelGroup(&master) == FMOD_OK && master) {
                    master->addGroup(group);
                }
                if (sys->createDSPByType(FMOD_DSP_TYPE_LIMITER, &limiter) == FMOD_OK && limiter) {
                    group->addDSP(0, limiter);
                }
            }
        }

        void play() {
            using namespace std::chrono;
            double now = duration<double>(steady_clock::now().time_since_epoch()).count();

            while (!recentStarts.empty() && now - recentStarts.front() >= kWindowSeconds) {
                recentStarts.pop_front();
            }

            if (recentStarts.size() >= kMaxStartsPerSecond) return;
            if (!recentStarts.empty() && now - recentStarts.back() < kMinSpacingSeconds) return;

            auto path = geode::utils::string::pathToString(Mod::get()->getResourcesDir() / "remi-squeak.ogg");
            if (path.empty()) return;

            auto* engine = FMODAudioEngine::sharedEngine();
            if (!engine) return;

            float sfxVol = std::clamp(engine->m_sfxVolume, 0.f, 1.f);
            if (sfxVol <= 0.001f) return;

            recentStarts.push_back(now);

            size_t overlapCount = 0;
            for (double t : recentStarts) {
                if (now - t < 0.45) {
                    ++overlapCount;
                }
            }

            float attenuated = std::min(0.70f, (0.72f / std::sqrt(static_cast<float>(std::max<size_t>(1, overlapCount)))) * sfxVol);

            if (auto* sys = engine->m_system) {
                ensureGroup(sys);

                if (!sound) {
                    sys->createSound(path.c_str(), FMOD_DEFAULT | FMOD_CREATESAMPLE, nullptr, &sound);
                }

                if (sound) {
                    FMOD::Channel* ch = nullptr;
                    if (sys->playSound(sound, group, true, &ch) == FMOD_OK && ch) {
                        ch->setVolume(attenuated);
                        ch->setPaused(false);
                        return;
                    }
                }
            }

            engine->playEffect(path);
        }
    };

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
            memeSpr->setScale(0.54f);
            memeSpr->setPosition({ 0.f, 2.f });
            memeSpr->runAction(CCRepeatForever::create(CCSequence::create(
                CCEaseSineInOut::create(CCSpawn::create(
                    CCRotateTo::create(1.1f, 4.f),
                    CCScaleTo::create(1.1f, 0.57f),
                    nullptr
                )),
                CCEaseSineInOut::create(CCSpawn::create(
                    CCRotateTo::create(1.1f, -4.f),
                    CCScaleTo::create(1.1f, 0.54f),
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
    struct Fields {
        Ref<CCNode> m_remiBounceNode;
    };

    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("SecretLayer3::init", "geode.node-ids");
    }

    void onRemiTapped(CCObject*) {
        RemiSqueakAudio::get().play();

        if (auto* bounce = m_fields->m_remiBounceNode.data()) {
            bounce->stopAllActions();
            bounce->setScale(1.f);
            bounce->runAction(CCSequence::create(
                CCEaseSineOut::create(CCScaleTo::create(0.06f, 1.09f, 0.88f)),
                CCEaseSineInOut::create(CCScaleTo::create(0.10f, 0.97f, 1.05f)),
                CCEaseSineInOut::create(CCScaleTo::create(0.09f, 1.f, 1.f)),
                nullptr
            ));
        }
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

            auto* bounceNode = CCNode::create();
            bounceNode->setID("remi-bounce-node"_spr);
            bounceNode->setPosition({ 0.f, -12.f });
            eggRoot->addChild(bounceNode, 1);
            m_fields->m_remiBounceNode = bounceNode;

            remiSpr->setID("remi-nap-sprite"_spr);
            remiSpr->setScale(kRemiScale);
            remiSpr->setAnchorPoint({ 0.5f, 0.f });
            remiSpr->setPosition({ 0.f, 0.f });
            remiSpr->runAction(CCRepeatForever::create(CCSequence::create(
                CCEaseSineInOut::create(CCScaleTo::create(1.5f, kRemiScale * 1.03f, kRemiScale * 0.96f)),
                CCEaseSineInOut::create(CCScaleTo::create(1.5f, kRemiScale, kRemiScale)),
                nullptr
            )));
            bounceNode->addChild(remiSpr, 1);

            auto hitSize = remiSpr->getScaledContentSize();
            auto* hitNode = CCNode::create();
            hitNode->setContentSize(hitSize);

            auto* tapItem = CCMenuItemSprite::create(
                hitNode,
                nullptr,
                this,
                menu_selector(AVSBasementLayer::onRemiTapped)
            );
            tapItem->setID("remi-tap-hitbox"_spr);
            tapItem->setAnchorPoint({ 0.5f, 0.f });
            tapItem->setPosition({ 0.f, -12.f });

            auto* tapMenu = CCMenu::create();
            tapMenu->setID("remi-tap-menu"_spr);
            tapMenu->setPosition({ 0.f, 0.f });
            tapMenu->addChild(tapItem);
            eggRoot->addChild(tapMenu, 3);
        }

        addSleepZs(eggRoot, { 12.f, 16.f });
        eggRoot->addChild(createDreamBubble(), 2);

        return true;
    }
};