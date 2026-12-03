#include <Geode/Geode.hpp>
#include <Geode/modify/GJGarageLayer.hpp>
#include <Geode/utils/NodeIDs.hpp>
#include <algorithm>
#include <cctype>
#include <string>

using namespace geode::prelude;

namespace {
    constexpr auto kOverlayId = "avs-icon-progress-overlay"_spr;

    std::string toLowerCopy(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return s;
    }

    std::string formatCompactInt(int val) {
        if (val >= 1000000) {
            return fmt::format("{:.1f}M", val / 1000000.0f);
        }
        if (val >= 10000) {
            return fmt::format("{}k", val / 1000);
        }
        if (val >= 1000) {
            return fmt::format("{:.1f}k", val / 1000.0f);
        }
        return fmt::format("{}", val);
    }

    struct UnlockProgress {
        bool showBar = false;
        int current = 0;
        int target = 1;
        ccColor3B color{ 100, 225, 255 };
        std::string label;
    };

    std::string classifySpecialDescription(std::string const& desc) {
        auto lower = toLowerCopy(desc);
        if (lower.find("gauntlet") != std::string::npos) return "Gauntlet";
        if (lower.find("wraith") != std::string::npos) return "Wraith";
        if (lower.find("path") != std::string::npos) return "Path";
        if (lower.find("tower") != std::string::npos) return "Tower";
        if (lower.find("vault") != std::string::npos || lower.find("chamber") != std::string::npos) return "Vault";
        if (lower.find("chest") != std::string::npos || lower.find("key") != std::string::npos) return "Chest";
        if (lower.find("list") != std::string::npos) return "Lists";
        if (lower.find("meltdown") != std::string::npos) return "Meltdown";
        if (lower.find("subzero") != std::string::npos) return "SubZero";
        if (lower.find("world") != std::string::npos) return "World";
        if (lower.find("event") != std::string::npos) return "Event";
        if (lower.find("2.21") != std::string::npos) return "2.21";
        return "";
    }

    UnlockProgress computeUnlockProgress(int itemID, IconType iconType) {
        UnlockProgress out;
        auto* gm = GameManager::get();
        auto* gsm = GameStatsManager::sharedState();
        auto* am = AchievementManager::sharedState();
        if (!gm || !gsm || !am) return out;

        UnlockType unlockType = gm->iconTypeToUnlockType(iconType);
        int state = gsm->getItemUnlockState(itemID, unlockType);

        if (state >= 4 && state <= 8) {
            if (auto* storeItem = gsm->getStoreItem(itemID, static_cast<int>(unlockType))) {
                int price = storeItem->m_price.value();
                if (price > 0) {
                    auto key = storeItem->getCurrencyKey();
                    int cur = gsm->getStat(key.c_str());
                    out.showBar = true;
                    out.current = std::clamp(cur, 0, price);
                    out.target = price;
                    out.color = key == "29" ? ccColor3B{ 110, 240, 255 } : ccColor3B{ 90, 220, 255 };
                    out.label = fmt::format("{}/{}", formatCompactInt(out.current), formatCompactInt(price));
                    return out;
                }
            }
            out.color = { 110, 215, 255 };
            out.label = "Shop";
            return out;
        }

        if (state == 2) {
            auto desc = gsm->getSpecialUnlockDescription(itemID, unlockType, false);
            auto tag = classifySpecialDescription(desc);
            out.color = { 255, 195, 70 };
            out.label = tag.empty() ? "Chest" : tag;
            return out;
        }

        if (state == 3) {
            auto desc = gsm->getSpecialUnlockDescription(itemID, unlockType, false);
            auto tag = classifySpecialDescription(desc);
            out.color = { 225, 145, 255 };
            out.label = tag.empty() ? "Chest" : tag;
            return out;
        }

        if (state == 1) {
            auto achID = am->achievementForUnlock(itemID, unlockType);
            int limit = am->limitForAchievement(achID);
            auto lowerAch = toLowerCopy(achID);

            auto matchStat = [&](std::string const& prefix, char const* statKey, ccColor3B col) -> bool {
                if (!lowerAch.starts_with(prefix)) return false;
                if (limit <= 1) return false;
                int cur = gsm->getStat(statKey);
                out.showBar = true;
                out.current = std::clamp(cur, 0, limit);
                out.target = limit;
                out.color = col;
                out.label = fmt::format("{}/{}", formatCompactInt(out.current), formatCompactInt(limit));
                return true;
            };

            if (matchStat("geometry.ach.stars", "6", { 255, 220, 60 })) return out;
            if (matchStat("geometry.ach.moons", "28", { 120, 235, 255 })) return out;
            if (matchStat("geometry.ach.demon", "5", { 255, 85, 95 })) return out;
            if (matchStat("geometry.ach.coins", "8", { 255, 200, 45 })) return out;
            if (matchStat("geometry.ach.usercoins", "12", { 215, 235, 255 })) return out;
            if (matchStat("geometry.ach.diamonds", "13", { 95, 230, 255 })) return out;
            if (matchStat("geometry.ach.orbs", "22", { 100, 220, 255 })) return out;
            if (matchStat("geometry.ach.daily", "15", { 255, 180, 75 })) return out;
            if (matchStat("geometry.ach.mappacks", "7", { 145, 255, 130 })) return out;
            if (matchStat("geometry.ach.insane", "42", { 255, 110, 230 })) return out;
            if (matchStat("geometry.ach.destroy", "9", { 255, 140, 100 })) return out;
            if (matchStat("geometry.ach.like", "10", { 130, 255, 165 })) return out;
            if (matchStat("geometry.ach.rate", "11", { 255, 230, 120 })) return out;
            if (matchStat("geometry.ach.jumps", "1", { 180, 255, 120 })) return out;
            if (matchStat("geometry.ach.attempts", "2", { 255, 165, 110 })) return out;
            if (matchStat("geometry.ach.shardfire", "16", { 255, 110, 55 })) return out;
            if (matchStat("geometry.ach.shardice", "17", { 115, 225, 255 })) return out;
            if (matchStat("geometry.ach.shardpoison", "18", { 120, 240, 95 })) return out;
            if (matchStat("geometry.ach.shardshadow", "19", { 190, 110, 255 })) return out;
            if (matchStat("geometry.ach.shardlava", "20", { 255, 85, 45 })) return out;
            if (matchStat("geometry.ach.shardearth", "30", { 140, 225, 105 })) return out;
            if (matchStat("geometry.ach.shardblood", "31", { 235, 65, 85 })) return out;
            if (matchStat("geometry.ach.shardmetal", "32", { 190, 210, 225 })) return out;
            if (matchStat("geometry.ach.shardlight", "33", { 255, 250, 160 })) return out;
            if (matchStat("geometry.ach.shardsoul", "34", { 245, 120, 240 })) return out;

            if (lowerAch.starts_with("geometry.ach.shardbonus2") && limit > 1) {
                int minShard = std::min({
                    gsm->getStat("30"), gsm->getStat("31"), gsm->getStat("32"),
                    gsm->getStat("33"), gsm->getStat("34")
                });
                out.showBar = true;
                out.current = std::clamp(minShard, 0, limit);
                out.target = limit;
                out.color = { 235, 165, 255 };
                out.label = fmt::format("{}/{}", out.current, limit);
                return out;
            }

            if (lowerAch.starts_with("geometry.ach.shardbonus") && limit > 1) {
                int minShard = std::min({
                    gsm->getStat("16"), gsm->getStat("17"), gsm->getStat("18"),
                    gsm->getStat("19"), gsm->getStat("20")
                });
                out.showBar = true;
                out.current = std::clamp(minShard, 0, limit);
                out.target = limit;
                out.color = { 255, 185, 120 };
                out.label = fmt::format("{}/{}", out.current, limit);
                return out;
            }

            if (limit > 1) {
                int pct = std::clamp(am->percentForAchievement(achID.c_str()), 0, 100);
                out.showBar = true;
                out.current = (pct * limit) / 100;
                out.target = limit;
                out.color = { 130, 235, 145 };
                out.label = fmt::format("{}/{}", formatCompactInt(out.current), formatCompactInt(limit));
                return out;
            }

            auto desc = GJGarageLayer::descriptionForUnlock(itemID, unlockType);
            auto tag = classifySpecialDescription(desc);
            if (!tag.empty()) {
                out.color = { 255, 200, 110 };
                out.label = tag;
                return out;
            }
            if (lowerAch.find("gauntlet") != std::string::npos) {
                out.color = { 255, 160, 80 };
                out.label = "Gauntlet";
                return out;
            }
            if (lowerAch.find("vault") != std::string::npos || lowerAch.find("secret") != std::string::npos) {
                out.color = { 190, 145, 255 };
                out.label = "Vault";
                return out;
            }
            if (lowerAch.find("md") != std::string::npos) {
                out.color = { 255, 130, 75 };
                out.label = "Meltdown";
                return out;
            }
            if (lowerAch.find("subzero") != std::string::npos) {
                out.color = { 110, 220, 255 };
                out.label = "SubZero";
                return out;
            }
            if (lowerAch.find("world") != std::string::npos) {
                out.color = { 140, 255, 145 };
                out.label = "World";
                return out;
            }
            out.color = { 215, 215, 215 };
            out.label = "Level";
            return out;
        }

        auto specialDesc = gsm->getSpecialUnlockDescription(itemID, unlockType, false);
        auto tag = classifySpecialDescription(specialDesc);
        if (!tag.empty()) {
            out.color = { 210, 175, 255 };
            out.label = tag;
        } else {
            out.color = { 185, 185, 185 };
            out.label = "Secret";
        }
        return out;
    }

    CCNode* createOverlayNode(UnlockProgress const& info) {
        auto* root = CCNode::create();
        root->setID(kOverlayId);
        root->setAnchorPoint({ 0.5f, 0.f });
        root->setZOrder(45);

        if (info.showBar && info.target > 0) {
            constexpr float kBarW = 24.f;
            constexpr float kBarH = 4.f;
            float ratio = std::clamp(static_cast<float>(info.current) / static_cast<float>(info.target), 0.f, 1.f);

            root->setContentSize({ kBarW + 2.f, 12.f });

            auto* border = CCLayerColor::create({ 0, 0, 0, 215 }, kBarW + 2.f, kBarH + 2.f);
            border->setTouchEnabled(false);
            border->ignoreAnchorPointForPosition(false);
            border->setAnchorPoint({ 0.5f, 0.f });
            border->setPosition({ (kBarW + 2.f) * 0.5f, 0.f });
            root->addChild(border, 1);

            auto* track = CCLayerColor::create({ 38, 38, 46, 235 }, kBarW, kBarH);
            track->setTouchEnabled(false);
            track->ignoreAnchorPointForPosition(false);
            track->setAnchorPoint({ 0.f, 0.f });
            track->setPosition({ 1.f, 1.f });
            border->addChild(track, 1);

            float fillW = kBarW * ratio;
            if (fillW > 0.4f) {
                auto* fill = CCLayerColor::create(
                    { info.color.r, info.color.g, info.color.b, 255 },
                    fillW,
                    kBarH
                );
                fill->setTouchEnabled(false);
                fill->ignoreAnchorPointForPosition(false);
                fill->setAnchorPoint({ 0.f, 0.f });
                fill->setPosition({ 0.f, 0.f });
                track->addChild(fill, 1);
            }

            auto* textBg = CCLayerColor::create({ 0, 0, 0, 175 }, kBarW + 2.f, 6.5f);
            textBg->setTouchEnabled(false);
            textBg->ignoreAnchorPointForPosition(false);
            textBg->setAnchorPoint({ 0.5f, 0.f });
            textBg->setPosition({ (kBarW + 2.f) * 0.5f, kBarH + 1.5f });
            root->addChild(textBg, 1);

            auto* lbl = CCLabelBMFont::create(info.label.c_str(), "chatFont.fnt");
            lbl->setColor({ 255, 255, 255 });
            lbl->setAnchorPoint({ 0.5f, 0.5f });
            lbl->limitLabelWidth(kBarW, 0.36f, 0.14f);
            lbl->setPosition({ (kBarW + 2.f) * 0.5f, kBarH + 4.8f });
            root->addChild(lbl, 2);
        } else {
            constexpr float kTagW = 24.f;
            constexpr float kTagH = 7.5f;
            root->setContentSize({ kTagW, kTagH });

            auto* pill = CCLayerColor::create({ 0, 0, 0, 200 }, kTagW, kTagH);
            pill->setTouchEnabled(false);
            pill->ignoreAnchorPointForPosition(false);
            pill->setAnchorPoint({ 0.5f, 0.f });
            pill->setPosition({ kTagW * 0.5f, 0.f });
            root->addChild(pill, 1);

            auto* lbl = CCLabelBMFont::create(info.label.c_str(), "chatFont.fnt");
            lbl->setColor(info.color);
            lbl->setAnchorPoint({ 0.5f, 0.5f });
            lbl->limitLabelWidth(kTagW - 2.f, 0.35f, 0.14f);
            lbl->setPosition({ kTagW * 0.5f, kTagH * 0.5f });
            root->addChild(lbl, 2);
        }

        return root;
    }

    void decorateButton(CCNode* btn, IconType iconType) {
        if (!btn) return;
        if (auto* old = btn->getChildByID(kOverlayId)) {
            old->removeFromParent();
        }

        if (!Mod::get()->getSettingValue<bool>("icon-progress-bars")) return;

        int itemID = btn->getTag();
        if (itemID <= 0) return;

        auto* gm = GameManager::get();
        if (!gm || gm->isIconUnlocked(itemID, iconType)) return;

        auto info = computeUnlockProgress(itemID, iconType);
        if (info.label.empty()) return;

        if (auto* overlay = createOverlayNode(info)) {
            auto size = btn->getContentSize();
            overlay->setPosition({ size.width * 0.5f, 1.f });
            btn->addChild(overlay);
        }
    }

    void decorateBar(ListButtonBar* bar, IconType iconType) {
        if (!bar || !bar->m_pages) return;

        for (auto* pageNode : CCArrayExt<CCNode*>(bar->m_pages)) {
            auto* menu = pageNode->getChildByType<CCMenu>(0);
            if (!menu) continue;

            for (auto* child : CCArrayExt<CCNode*>(menu->getChildren())) {
                if (auto* btn = typeinfo_cast<CCMenuItemSpriteExtra*>(child)) {
                    decorateButton(btn, iconType);
                }
            }
        }
    }
}

class $modify(AVSProgressGarageLayer, GJGarageLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("GJGarageLayer::init", "geode.node-ids");
        (void)self.setHookPriorityAfterPost("GJGarageLayer::setupPage", "geode.node-ids");
        (void)self.setHookPriorityAfterPost("GJGarageLayer::setupSpecialPage", "geode.node-ids");
    }

    void setupPage(int page, IconType type) {
        GJGarageLayer::setupPage(page, type);

        if (type != IconType::Special && m_iconSelection) {
            decorateBar(m_iconSelection, type);
        }
    }

    void setupSpecialPage() {
        GJGarageLayer::setupSpecialPage();

        if (m_iconSelection) {
            decorateBar(m_iconSelection, IconType::Special);

            if (auto* shipFireBar = m_iconSelection->getChildByType<ListButtonBar>(0)) {
                decorateBar(shipFireBar, IconType::ShipFire);
            }

            if (auto* animMenu = typeinfo_cast<CCMenu*>(m_iconSelection->getChildByTag(1000))) {
                for (auto* child : CCArrayExt<CCNode*>(animMenu->getChildren())) {
                    if (auto* btn = typeinfo_cast<CCMenuItemSpriteExtra*>(child)) {
                        int id = btn->getTag();
                        if (id >= 18 && id <= 20) {
                            decorateButton(btn, IconType::Item);
                        }
                    }
                }
            }
        }
    }
};
