#include <Geode/Geode.hpp>
#include <Geode/modify/GJGarageLayer.hpp>
#include <Geode/modify/CharacterColorPage.hpp>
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

    int parseFirstTargetNumber(std::string const& lowerDesc) {
        std::string cleaned = lowerDesc;
        size_t tierPos = cleaned.find("tier ");
        while (tierPos != std::string::npos) {
            size_t endPos = tierPos + 5;
            while (endPos < cleaned.size() && std::isdigit(static_cast<unsigned char>(cleaned[endPos]))) {
                cleaned[endPos] = ' ';
                ++endPos;
            }
            tierPos = cleaned.find("tier ", endPos);
        }

        for (size_t i = 0; i < cleaned.size(); ++i) {
            if (!std::isdigit(static_cast<unsigned char>(cleaned[i]))) continue;

            std::string digits;
            size_t j = i;
            while (j < cleaned.size()) {
                char c = cleaned[j];
                if (std::isdigit(static_cast<unsigned char>(c))) {
                    digits.push_back(c);
                } else if (c == ',' && j + 1 < cleaned.size() && std::isdigit(static_cast<unsigned char>(cleaned[j + 1]))) {
                } else {
                    break;
                }
                ++j;
            }

            if (!digits.empty()) {
                return geode::utils::numFromString<int>(digits).unwrapOr(0);
            }
            i = j;
        }
        return 0;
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
        if (lower.find("2.21") != std::string::npos) return "2.21";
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
        return "";
    }

    UnlockProgress progressFromDescription(std::string const& desc, std::string const& achID, int gameEdition) {
        UnlockProgress out;
        auto* gsm = GameStatsManager::sharedState();
        auto* am = AchievementManager::sharedState();
        if (!gsm || !am) return out;

        auto lower = toLowerCopy(desc);
        auto lowerAch = toLowerCopy(achID);

        if (lower.find("2.21") != std::string::npos) {
            out.color = { 170, 205, 255 };
            out.label = "2.21";
            return out;
        }

        if (lower.find("level 1-3") != std::string::npos || lowerAch.find("steam") != std::string::npos) {
            int done = (gsm->hasCompletedMainLevel(1) ? 1 : 0)
                + (gsm->hasCompletedMainLevel(2) ? 1 : 0)
                + (gsm->hasCompletedMainLevel(3) ? 1 : 0);
            out.showBar = true;
            out.current = done;
            out.target = 3;
            out.color = { 130, 215, 255 };
            out.label = fmt::format("{}/3", done);
            return out;
        }

        int target = parseFirstTargetNumber(lower);
        int pct = achID.empty() ? 0 : std::clamp(am->percentForAchievement(achID.c_str()), 0, 100);

        auto makeStatBar = [&](int cur, int goal, ccColor3B col) -> UnlockProgress {
            UnlockProgress r;
            r.showBar = true;
            r.current = std::clamp(cur, 0, goal);
            r.target = goal;
            r.color = col;
            r.label = fmt::format("{}/{}", formatCompactInt(r.current), formatCompactInt(goal));
            return r;
        };

        if (target > 0) {
            if (lower.find("tier 1 shard") != std::string::npos || lowerAch.starts_with("geometry.ach.shardbonus0")) {
                int minTier1 = std::min({
                    gsm->getStat("16"), gsm->getStat("17"), gsm->getStat("18"),
                    gsm->getStat("19"), gsm->getStat("20")
                });
                return makeStatBar(minTier1, target, { 255, 185, 115 });
            }
            if (lower.find("tier 2 shard") != std::string::npos || lowerAch.starts_with("geometry.ach.shardbonus2")) {
                int minTier2 = std::min({
                    gsm->getStat("30"), gsm->getStat("31"), gsm->getStat("32"),
                    gsm->getStat("33"), gsm->getStat("34")
                });
                return makeStatBar(minTier2, target, { 235, 165, 255 });
            }
            if (lower.find("fire shard") != std::string::npos) return makeStatBar(gsm->getStat("16"), target, { 255, 110, 55 });
            if (lower.find("ice shard") != std::string::npos) return makeStatBar(gsm->getStat("17"), target, { 115, 225, 255 });
            if (lower.find("poison shard") != std::string::npos) return makeStatBar(gsm->getStat("18"), target, { 120, 240, 95 });
            if (lower.find("shadow shard") != std::string::npos) return makeStatBar(gsm->getStat("19"), target, { 190, 110, 255 });
            if (lower.find("lava shard") != std::string::npos) return makeStatBar(gsm->getStat("20"), target, { 255, 85, 45 });
            if (lower.find("earth shard") != std::string::npos) return makeStatBar(gsm->getStat("30"), target, { 140, 225, 105 });
            if (lower.find("blood shard") != std::string::npos) return makeStatBar(gsm->getStat("31"), target, { 235, 65, 85 });
            if (lower.find("metal shard") != std::string::npos) return makeStatBar(gsm->getStat("32"), target, { 190, 210, 225 });
            if (lower.find("light shard") != std::string::npos) return makeStatBar(gsm->getStat("33"), target, { 255, 250, 160 });
            if (lower.find("soul shard") != std::string::npos) return makeStatBar(gsm->getStat("34"), target, { 245, 120, 240 });

            if (lower.find("stars") != std::string::npos) return makeStatBar(gsm->getStat("6"), target, { 255, 220, 60 });
            if (lower.find("moons") != std::string::npos) return makeStatBar(gsm->getStat("28"), target, { 120, 235, 255 });
            if (lower.find("user coins") != std::string::npos) return makeStatBar(gsm->getStat("12"), target, { 215, 235, 255 });
            if (lower.find("secret coins") != std::string::npos || lower.find("coins") != std::string::npos) {
                return makeStatBar(gsm->getStat("8"), target, { 255, 200, 45 });
            }
            if (lower.find("diamonds") != std::string::npos) return makeStatBar(gsm->getStat("13"), target, { 95, 230, 255 });
            if (lower.find("orbs") != std::string::npos) return makeStatBar(gsm->getStat("22"), target, { 100, 220, 255 });
            if (lower.find("daily") != std::string::npos) return makeStatBar(gsm->getStat("15"), target, { 255, 180, 75 });
            if (lower.find("map pack") != std::string::npos) return makeStatBar(gsm->getStat("7"), target, { 145, 255, 130 });
            if (lower.find("insane") != std::string::npos) return makeStatBar(gsm->getStat("42"), target, { 255, 110, 230 });
            if (lower.find("demon") != std::string::npos) {
                if (lower.find("platformer") != std::string::npos) {
                    return makeStatBar((pct * target) / 100, target, { 255, 85, 95 });
                }
                return makeStatBar(gsm->getStat("5"), target, { 255, 85, 95 });
            }
            if (lower.find("user created") != std::string::npos) {
                return makeStatBar(gsm->getStat("4"), target, { 115, 235, 160 });
            }
            if (lower.find("like or dislike") != std::string::npos) {
                return makeStatBar(gsm->getStat("10"), target, { 130, 255, 165 });
            }
            if (lower.find("likes on a created") != std::string::npos || lower.find("created level") != std::string::npos) {
                return makeStatBar((pct * target) / 100, target, { 255, 210, 110 });
            }
            if (lower.find("rate the difficulty") != std::string::npos || lower.find("rate ") != std::string::npos) {
                return makeStatBar(gsm->getStat("11"), target, { 255, 230, 120 });
            }
            if (lower.find("attempt") != std::string::npos) return makeStatBar(gsm->getStat("2"), target, { 255, 165, 110 });
            if (lower.find("jump") != std::string::npos) return makeStatBar(gsm->getStat("1"), target, { 180, 255, 120 });
            if (lower.find("destroy") != std::string::npos) return makeStatBar(gsm->getStat("9"), target, { 255, 140, 100 });
            if (lower.find("list") != std::string::npos) return makeStatBar(gsm->getStat("41"), target, { 170, 230, 255 });
            if (lower.find("gauntlet") != std::string::npos) return makeStatBar(gsm->getStat("40"), target, { 255, 165, 80 });
            if (lower.find("friend") != std::string::npos) return makeStatBar((pct * target) / 100, target, { 165, 230, 255 });

            return makeStatBar((pct * target) / 100, target, { 130, 235, 145 });
        }

        if (lower.find("gauntlet") != std::string::npos) {
            out.color = { 255, 165, 80 };
            out.label = "Gauntlet";
            return out;
        }
        if (lower.find("vault") != std::string::npos || lower.find("chamber") != std::string::npos || lowerAch.find("secret") != std::string::npos) {
            out.color = { 195, 150, 255 };
            out.label = "Vault";
            return out;
        }

        ccColor3B beatColor{ 140, 225, 145 };
        if (gameEdition == 4 || lower.find("seven seas") != std::string::npos || lower.find("viking") != std::string::npos || lower.find("airborne") != std::string::npos) {
            beatColor = { 255, 140, 70 };
        } else if (gameEdition == 3 || lower.find("press start") != std::string::npos || lower.find("nock em") != std::string::npos || lower.find("power trip") != std::string::npos) {
            beatColor = { 95, 220, 255 };
        } else if (gameEdition == 2) {
            beatColor = { 130, 255, 140 };
        }

        out.showBar = true;
        out.current = 0;
        out.target = 1;
        out.color = beatColor;
        out.label = "0/1";
        return out;
    }

    UnlockProgress computeUnlockProgress(int itemID, UnlockType unlockType) {
        UnlockProgress out;
        auto* gsm = GameStatsManager::sharedState();
        auto* am = AchievementManager::sharedState();
        if (!gsm || !am) return out;

        int state = gsm->getItemUnlockState(itemID, unlockType);
        auto specialDesc = gsm->getSpecialUnlockDescription(itemID, unlockType, false);
        auto specialTag = classifySpecialDescription(specialDesc);

        if (!specialDesc.empty()) {
            if (specialTag == "2.21") {
                out.color = { 170, 205, 255 };
                out.label = "2.21";
                return out;
            }
            if (!specialTag.empty()) {
                out.color = specialTag == "Gauntlet" ? ccColor3B{ 255, 165, 80 } : ccColor3B{ 225, 165, 255 };
                out.label = specialTag;
                return out;
            }
        }

        if (state >= 4 && state <= 8) {
            if (auto* storeItem = gsm->getStoreItem(itemID, static_cast<int>(unlockType))) {
                int price = storeItem->m_price.value();
                if (price > 0) {
                    auto key = storeItem->getCurrencyKey();
                    int cur = gsm->getStat(key.c_str());
                    out.showBar = true;
                    out.current = std::clamp(cur, 0, price);
                    out.target = price;
                    if (cur >= price) {
                        out.color = { 85, 245, 115 };
                    } else {
                        out.color = key == "29" ? ccColor3B{ 110, 240, 255 } : ccColor3B{ 90, 220, 255 };
                    }
                    out.label = fmt::format("{}/{}", formatCompactInt(out.current), formatCompactInt(price));
                    return out;
                }
            }
            out.color = { 110, 215, 255 };
            out.label = "Shop";
            return out;
        }

        if (state == 2 || state == 3) {
            out.color = state == 2 ? ccColor3B{ 255, 195, 70 } : ccColor3B{ 225, 145, 255 };
            out.label = "Chest";
            return out;
        }

        if (state == 1) {
            auto achID = am->achievementForUnlock(itemID, unlockType);
            int edition = achID.empty() ? 0 : am->limitForAchievement(achID);
            auto desc = GJGarageLayer::descriptionForUnlock(itemID, unlockType);
            if (desc.empty() && !achID.empty()) {
                return progressFromDescription(achID, achID, edition);
            }
            return progressFromDescription(desc, achID, edition);
        }

        out.color = { 170, 205, 255 };
        out.label = "2.21";
        return out;
    }

    CCNode* createOverlayNode(UnlockProgress const& info, float barWidth, float textScale) {
        auto* root = CCNode::create();
        root->setID(kOverlayId);
        root->setAnchorPoint({ 0.5f, 0.f });
        root->setZOrder(45);

        if (info.showBar && info.target > 0) {
            float barH = barWidth < 20.f ? 3.5f : 4.f;
            float textH = barWidth < 20.f ? 5.5f : 6.5f;
            float ratio = std::clamp(static_cast<float>(info.current) / static_cast<float>(info.target), 0.f, 1.f);

            root->setContentSize({ barWidth + 2.f, barH + textH + 2.f });

            auto* border = CCLayerColor::create({ 0, 0, 0, 215 }, barWidth + 2.f, barH + 2.f);
            border->setTouchEnabled(false);
            border->ignoreAnchorPointForPosition(false);
            border->setAnchorPoint({ 0.5f, 0.f });
            border->setPosition({ (barWidth + 2.f) * 0.5f, 0.f });
            root->addChild(border, 1);

            auto* track = CCLayerColor::create({ 38, 38, 46, 235 }, barWidth, barH);
            track->setTouchEnabled(false);
            track->ignoreAnchorPointForPosition(false);
            track->setAnchorPoint({ 0.f, 0.f });
            track->setPosition({ 1.f, 1.f });
            border->addChild(track, 1);

            float fillW = barWidth * ratio;
            if (fillW > 0.4f) {
                auto* fill = CCLayerColor::create(
                    { info.color.r, info.color.g, info.color.b, 255 },
                    fillW,
                    barH
                );
                fill->setTouchEnabled(false);
                fill->ignoreAnchorPointForPosition(false);
                fill->setAnchorPoint({ 0.f, 0.f });
                fill->setPosition({ 0.f, 0.f });
                track->addChild(fill, 1);
            }

            auto* textBg = CCLayerColor::create({ 0, 0, 0, 175 }, barWidth + 2.f, textH);
            textBg->setTouchEnabled(false);
            textBg->ignoreAnchorPointForPosition(false);
            textBg->setAnchorPoint({ 0.5f, 0.f });
            textBg->setPosition({ (barWidth + 2.f) * 0.5f, barH + 1.5f });
            root->addChild(textBg, 1);

            auto* lbl = CCLabelBMFont::create(info.label.c_str(), "chatFont.fnt");
            lbl->setColor({ 255, 255, 255 });
            lbl->setAnchorPoint({ 0.5f, 0.5f });
            lbl->limitLabelWidth(barWidth, textScale, 0.12f);
            lbl->setPosition({ (barWidth + 2.f) * 0.5f, barH + 1.5f + textH * 0.5f });
            root->addChild(lbl, 2);
        } else {
            float tagH = barWidth < 20.f ? 6.5f : 7.5f;
            root->setContentSize({ barWidth, tagH });

            auto* pill = CCLayerColor::create({ 0, 0, 0, 200 }, barWidth, tagH);
            pill->setTouchEnabled(false);
            pill->ignoreAnchorPointForPosition(false);
            pill->setAnchorPoint({ 0.5f, 0.f });
            pill->setPosition({ barWidth * 0.5f, 0.f });
            root->addChild(pill, 1);

            auto* lbl = CCLabelBMFont::create(info.label.c_str(), "chatFont.fnt");
            lbl->setColor(info.color);
            lbl->setAnchorPoint({ 0.5f, 0.5f });
            lbl->limitLabelWidth(barWidth - 2.f, textScale, 0.12f);
            lbl->setPosition({ barWidth * 0.5f, tagH * 0.5f });
            root->addChild(lbl, 2);
        }

        return root;
    }

    void decorateIconButton(CCNode* btn, IconType iconType) {
        if (!btn) return;
        if (auto* old = btn->getChildByID(kOverlayId)) {
            old->removeFromParent();
        }

        if (!Mod::get()->getSettingValue<bool>("icon-progress-bars")) return;

        int itemID = btn->getTag();
        if (itemID <= 0) return;

        auto* gm = GameManager::get();
        if (!gm || gm->isIconUnlocked(itemID, iconType)) return;

        auto info = computeUnlockProgress(itemID, gm->iconTypeToUnlockType(iconType));
        if (info.label.empty()) return;

        if (auto* overlay = createOverlayNode(info, 24.f, 0.36f)) {
            auto size = btn->getContentSize();
            overlay->setPosition({ size.width * 0.5f, 1.f });
            btn->addChild(overlay);
        }
    }

    void decorateColorButton(CCNode* btn, UnlockType unlockType) {
        if (!btn) return;
        if (auto* old = btn->getChildByID(kOverlayId)) {
            old->removeFromParent();
        }

        if (!Mod::get()->getSettingValue<bool>("icon-progress-bars")) return;

        int colorID = btn->getTag();
        if (colorID < 0) return;

        auto* gm = GameManager::get();
        if (!gm || gm->isColorUnlocked(colorID, unlockType)) return;

        auto info = computeUnlockProgress(colorID, unlockType);
        if (info.label.empty()) return;

        if (auto* overlay = createOverlayNode(info, 17.f, 0.28f)) {
            auto size = btn->getContentSize();
            overlay->setPosition({ size.width * 0.5f, 0.5f });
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
                    decorateIconButton(btn, iconType);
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
                            decorateIconButton(btn, IconType::Item);
                        }
                    }
                }
            }
        }
    }
};

class $modify(AVSProgressColorPage, CharacterColorPage) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("CharacterColorPage::init", "geode.node-ids");
    }

    void refreshColorBars() {
        auto* colorsLayer = this->getChildByID("colors-layer");
        if (!colorsLayer) return;

        auto* buttonsMenu = typeinfo_cast<CCMenu*>(colorsLayer->getChildByID("buttons-menu"));
        if (!buttonsMenu) return;

        UnlockType unlockType = m_colorMode == 0 ? UnlockType::Col1 : UnlockType::Col2;
        for (auto* child : CCArrayExt<CCNode*>(buttonsMenu->getChildren())) {
            auto idStr = child->getID();
            if (idStr.empty() || !std::isdigit(static_cast<unsigned char>(idStr[0]))) {
                continue;
            }
            decorateColorButton(child, unlockType);
        }
    }

    bool init() {
        if (!CharacterColorPage::init()) return false;
        refreshColorBars();
        return true;
    }

    void updateColorMode(int mode) {
        CharacterColorPage::updateColorMode(mode);
        refreshColorBars();
    }
};
