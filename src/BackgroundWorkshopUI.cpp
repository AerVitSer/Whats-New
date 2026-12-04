#include "BackgroundManager.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/GJGarageLayer.hpp>
#include <Geode/ui/LazySprite.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/utils/NodeIDs.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace geode::prelude;
using namespace avsqol;

namespace {
    bool uiPathExists(asp::fs::Path const& p) {
        std::error_code ec;
        return std::filesystem::exists(std::filesystem::path(p.string()), ec);
    }

    std::string toLowerCopy(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return s;
    }

    CCNode* createGarageWorkshopIcon() {
        if (auto* custom = CCSprite::create("bg.png"_spr)) {
            geode::cocos::limitNodeSize(custom, { 34.f, 34.f }, 1.f, 0.05f);
            return custom;
        }
        return CircleButtonSprite::createWithSpriteFrameName(
            "GJ_paintBtn_001.png",
            1.f,
            CircleBaseColor::Cyan,
            CircleBaseSize::Small
        );
    }

    CCNode* createSpriteOrTextButton(char const* customSprite, char const* text, char const* btnBg, float iconMax, float btnScale) {
        if (customSprite && customSprite[0] != '\0') {
            if (auto* spr = CCSprite::create(customSprite)) {
                geode::cocos::limitNodeSize(spr, { iconMax, iconMax }, 1.f, 0.05f);
                return spr;
            }
        }
        auto* bs = ButtonSprite::create(text, "goldFont.fnt", btnBg, 0.7f);
        bs->setScale(btnScale);
        return bs;
    }

    CCNode* createDpadKeySprite(float rotationDeg) {
        auto* cap = CCScale9Sprite::create("square02b_001.png");
        cap->setContentSize({ 22.f, 22.f });
        cap->setColor({ 225, 228, 232 });
        cap->setOpacity(255);

        auto* border = CCScale9Sprite::create("square02b_001.png");
        border->setContentSize({ 24.f, 24.f });
        border->setColor({ 35, 35, 40 });
        border->setOpacity(255);
        border->setPosition({ 12.f, 12.f });

        cap->setPosition({ 12.f, 12.f });
        border->addChild(cap, 1);

        if (auto* arrow = CCSprite::create("arrow.png"_spr)) {
            geode::cocos::limitNodeSize(arrow, { 13.f, 13.f }, 1.f, 0.05f);
            arrow->setRotation(rotationDeg);
            arrow->setPosition({ 12.f, 12.f });
            border->addChild(arrow, 2);
        } else {
            auto* fallback = CCLabelBMFont::create("^", "bigFont.fnt");
            fallback->setScale(0.45f);
            fallback->setColor({ 20, 20, 20 });
            fallback->setRotation(rotationDeg);
            fallback->setPosition({ 12.f, 12.f });
            border->addChild(fallback, 2);
        }

        return border;
    }

    LazySprite* createThumbNode(asp::fs::Path const& thumbPath, asp::fs::Path const& fallbackFullPath, CCSize boxSize) {
        auto* spr = LazySprite::create(boxSize, false);
        spr->setAnchorPoint({ 0.5f, 0.5f });
        spr->setLoadCallback([weakSpr = WeakRef(spr), boxSize](Result<> res) {
            auto locked = weakSpr.lock();
            if (!locked) return;
            if (!res) {
                locked->initWithSpriteFrameName("GJ_unknownBtn_001.png");
            }
            geode::cocos::limitNodeSize(locked.data(), boxSize, 1.f, 0.05f);
        });
        if (uiPathExists(thumbPath)) {
            spr->loadFromFile(thumbPath);
        } else if (uiPathExists(fallbackFullPath)) {
            spr->loadFromFile(fallbackFullPath);
        } else {
            spr->initWithSpriteFrameName("GJ_unknownBtn_001.png");
            geode::cocos::limitNodeSize(spr, boxSize, 1.f, 0.05f);
        }
        return spr;
    }

    geode::ScrollLayer* createContainedScroll(CCNode* parent, CCSize size, CCPoint pos, int zOrder) {
        auto* clip = CCNode::create();
        clip->ignoreAnchorPointForPosition(false);
        clip->setAnchorPoint({ 0.f, 0.f });
        clip->setContentSize(size);
        clip->setPosition(pos);
        parent->addChild(clip, zOrder);

        auto* scroll = geode::ScrollLayer::create(size, true, true);
        scroll->ignoreAnchorPointForPosition(true);
        scroll->setAnchorPoint({ 0.f, 0.f });
        scroll->setPosition({ 0.f, 0.f });
        scroll->m_cutContent = true;
        clip->addChild(scroll, 1);

        scroll->m_contentLayer->ignoreAnchorPointForPosition(true);
        scroll->m_contentLayer->setAnchorPoint({ 0.f, 0.f });
        return scroll;
    }

    class RenameBgPopup : public geode::Popup {
    protected:
        Ref<geode::TextInput> m_input;
        std::function<void(std::string const&)> m_onDone;

        bool init(std::string const& initialName, std::function<void(std::string const&)> onDone) {
            if (!Popup::init(280.f, 145.f)) return false;
            m_onDone = std::move(onDone);
            this->setTitle("Rename Background");

            auto size = m_mainLayer->getContentSize();
            auto* input = geode::TextInput::create(220.f, "Background Name");
            input->setCommonFilter(CommonFilter::Any);
            input->setString(initialName, false);
            input->setPosition({ size.width * 0.5f, size.height * 0.54f });
            m_mainLayer->addChild(input, 4);
            m_input = input;

            auto* menu = CCMenu::create();
            menu->setPosition({ 0.f, 0.f });
            m_mainLayer->addChild(menu, 5);

            auto* saveSpr = ButtonSprite::create("Save", "goldFont.fnt", "GJ_button_01.png", 0.8f);
            saveSpr->setScale(0.75f);
            auto* saveBtn = CCMenuItemSpriteExtra::create(saveSpr, this, menu_selector(RenameBgPopup::onSave));
            saveBtn->setPosition({ size.width * 0.5f, 28.f });
            menu->addChild(saveBtn);

            return true;
        }

        void onSave(CCObject*) {
            if (!m_input) return;
            auto val = m_input->getString();
            if (val.empty()) {
                Notification::create("Name cannot be empty", NotificationIcon::Warning)->show();
                return;
            }
            if (m_onDone) m_onDone(val);
            this->onClose(nullptr);
        }

    public:
        static RenameBgPopup* create(std::string const& initialName, std::function<void(std::string const&)> onDone) {
            auto* ret = new RenameBgPopup();
            if (ret && ret->init(initialName, std::move(onDone))) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }
    };

    class BgColorPickPopup : public geode::Popup {
    protected:
        ccColor3B m_color{ 255, 255, 255 };
        std::function<void(ccColor3B)> m_onApply;

        Ref<CCLayerColor> m_previewSwatch;
        Ref<Slider> m_sliderR;
        Ref<Slider> m_sliderG;
        Ref<Slider> m_sliderB;
        Ref<CCLabelBMFont> m_lblR;
        Ref<CCLabelBMFont> m_lblG;
        Ref<CCLabelBMFont> m_lblB;
        Ref<geode::TextInput> m_hexInput;

        bool init(ccColor3B initial, std::function<void(ccColor3B)> onApply) {
            if (!Popup::init(310.f, 225.f)) return false;
            m_color = initial;
            m_onApply = std::move(onApply);
            this->setTitle("Background Tint Color");

            auto size = m_mainLayer->getContentSize();

            auto* swatchBorder = CCLayerColor::create({ 0, 0, 0, 230 }, 46.f, 46.f);
            swatchBorder->ignoreAnchorPointForPosition(false);
            swatchBorder->setAnchorPoint({ 0.5f, 0.5f });
            swatchBorder->setPosition({ 48.f, size.height - 66.f });
            m_mainLayer->addChild(swatchBorder, 2);

            auto* swatch = CCLayerColor::create({ m_color.r, m_color.g, m_color.b, 255 }, 42.f, 42.f);
            swatch->ignoreAnchorPointForPosition(false);
            swatch->setAnchorPoint({ 0.5f, 0.5f });
            swatch->setPosition({ 23.f, 23.f });
            swatchBorder->addChild(swatch, 1);
            m_previewSwatch = swatch;

            auto* hexInput = geode::TextInput::create(95.f, "#FFFFFF");
            hexInput->setCommonFilter(CommonFilter::Hex);
            hexInput->setMaxCharCount(6);
            hexInput->setScale(0.8f);
            hexInput->setPosition({ 48.f, size.height - 106.f });
            hexInput->setCallback([this](std::string const& s) {
                if (s.size() == 6) {
                    if (auto parsed = geode::cocos::cc3bFromHexString(s)) {
                        m_color = parsed.unwrap();
                        syncSlidersFromColor();
                        updatePreview();
                    }
                }
            });
            m_mainLayer->addChild(hexInput, 4);
            m_hexInput = hexInput;

            auto makeChannel = [&](char const* name, float y, uint8_t val, Ref<Slider>& outSlider, Ref<CCLabelBMFont>& outLbl, SEL_MenuHandler cb) {
                auto* lbl = CCLabelBMFont::create(fmt::format("{}: {}", name, val).c_str(), "bigFont.fnt");
                lbl->setScale(0.35f);
                lbl->setAnchorPoint({ 0.f, 0.5f });
                lbl->setPosition({ 100.f, y + 12.f });
                m_mainLayer->addChild(lbl, 4);
                outLbl = lbl;

                auto* sl = Slider::create(this, cb, 0.72f);
                sl->setPosition({ 196.f, y });
                sl->setValue(static_cast<float>(val) / 255.f);
                m_mainLayer->addChild(sl, 4);
                outSlider = sl;
            };

            makeChannel("R", size.height - 60.f, m_color.r, m_sliderR, m_lblR, menu_selector(BgColorPickPopup::onSliderChanged));
            makeChannel("G", size.height - 96.f, m_color.g, m_sliderG, m_lblG, menu_selector(BgColorPickPopup::onSliderChanged));
            makeChannel("B", size.height - 132.f, m_color.b, m_sliderB, m_lblB, menu_selector(BgColorPickPopup::onSliderChanged));

            auto* menu = CCMenu::create();
            menu->setPosition({ 0.f, 0.f });
            m_mainLayer->addChild(menu, 5);

            constexpr std::array<ccColor3B, 6> kPresets = {{
                { 255, 255, 255 },
                { 220, 220, 255 },
                { 255, 210, 235 },
                { 205, 255, 225 },
                { 255, 235, 190 },
                { 165, 165, 185 }
            }};
            for (size_t i = 0; i < kPresets.size(); ++i) {
                auto c = kPresets[i];
                auto* pBox = CCLayerColor::create({ c.r, c.g, c.b, 255 }, 20.f, 20.f);
                auto* pBtn = CCMenuItemSpriteExtra::create(pBox, this, menu_selector(BgColorPickPopup::onPreset));
                pBtn->setTag(static_cast<int>(i));
                pBtn->setPosition({ 65.f + static_cast<float>(i) * 36.f, 58.f });
                menu->addChild(pBtn);
            }

            auto* applySpr = ButtonSprite::create("Apply", "goldFont.fnt", "GJ_button_01.png", 0.8f);
            applySpr->setScale(0.72f);
            auto* applyBtn = CCMenuItemSpriteExtra::create(applySpr, this, menu_selector(BgColorPickPopup::onApplyClicked));
            applyBtn->setPosition({ size.width * 0.5f, 25.f });
            menu->addChild(applyBtn);

            updatePreview();
            return true;
        }

        void syncSlidersFromColor() {
            if (m_sliderR) m_sliderR->setValue(static_cast<float>(m_color.r) / 255.f);
            if (m_sliderG) m_sliderG->setValue(static_cast<float>(m_color.g) / 255.f);
            if (m_sliderB) m_sliderB->setValue(static_cast<float>(m_color.b) / 255.f);
        }

        void updatePreview() {
            if (m_previewSwatch) m_previewSwatch->setColor(m_color);
            if (m_lblR) m_lblR->setString(fmt::format("R: {}", m_color.r).c_str());
            if (m_lblG) m_lblG->setString(fmt::format("G: {}", m_color.g).c_str());
            if (m_lblB) m_lblB->setString(fmt::format("B: {}", m_color.b).c_str());
            if (m_hexInput) {
                m_hexInput->setString(geode::cocos::cc3bToHexString(m_color), false);
            }
        }

        void onSliderChanged(CCObject*) {
            if (m_sliderR) m_color.r = static_cast<uint8_t>(std::clamp(std::lround(m_sliderR->getValue() * 255.f), 0L, 255L));
            if (m_sliderG) m_color.g = static_cast<uint8_t>(std::clamp(std::lround(m_sliderG->getValue() * 255.f), 0L, 255L));
            if (m_sliderB) m_color.b = static_cast<uint8_t>(std::clamp(std::lround(m_sliderB->getValue() * 255.f), 0L, 255L));
            updatePreview();
        }

        void onPreset(CCObject* sender) {
            constexpr std::array<ccColor3B, 6> kPresets = {{
                { 255, 255, 255 },
                { 220, 220, 255 },
                { 255, 210, 235 },
                { 205, 255, 225 },
                { 255, 235, 190 },
                { 165, 165, 185 }
            }};
            int idx = sender->getTag();
            if (idx >= 0 && idx < static_cast<int>(kPresets.size())) {
                m_color = kPresets[idx];
                syncSlidersFromColor();
                updatePreview();
            }
        }

        void onApplyClicked(CCObject*) {
            if (m_onApply) m_onApply(m_color);
            this->onClose(nullptr);
        }

    public:
        static BgColorPickPopup* create(ccColor3B initial, std::function<void(ccColor3B)> onApply) {
            auto* ret = new BgColorPickPopup();
            if (ret && ret->init(initial, std::move(onApply))) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }
    };

    class CropTouchLayer : public CCLayer {
    public:
        CCNode* m_boundsNode = nullptr;
        std::function<void(CCPoint)> m_onPan;
        std::function<void(float)> m_onPinchZoom;
        std::map<int, CCPoint> m_touches;

        static CropTouchLayer* create(CCNode* boundsNode, std::function<void(CCPoint)> onPan, std::function<void(float)> onPinchZoom) {
            auto* ret = new CropTouchLayer();
            if (ret && ret->init()) {
                ret->m_boundsNode = boundsNode;
                ret->m_onPan = std::move(onPan);
                ret->m_onPinchZoom = std::move(onPinchZoom);
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }

        bool init() override {
            if (!CCLayer::init()) return false;
            this->setTouchMode(kCCTouchesOneByOne);
            this->setTouchEnabled(true);
            return true;
        }

        void registerWithTouchDispatcher() override {
            auto* td = CCDirector::get()->getTouchDispatcher();
            int prio = std::min(-128, td->getTargetPrio()) - 10;
            td->addTargetedDelegate(this, prio, true);
        }

        bool isInside(CCPoint worldPt) const {
            if (!m_boundsNode) return false;
            auto local = m_boundsNode->convertToNodeSpace(worldPt);
            auto sz = m_boundsNode->getContentSize();
            return local.x >= 0.f && local.y >= 0.f && local.x <= sz.width && local.y <= sz.height;
        }

        bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
            if (!touch || !this->isRunning() || !this->isVisible()) return false;
            CCPoint loc = touch->getLocation();
            if (!isInside(loc)) return false;
            m_touches[touch->getID()] = loc;
            return true;
        }

        void ccTouchMoved(CCTouch* touch, CCEvent*) override {
            if (!touch) return;
            auto it = m_touches.find(touch->getID());
            if (it == m_touches.end()) return;

            CCPoint cur = touch->getLocation();
            if (m_touches.size() == 1) {
                CCPoint delta = cur - it->second;
                it->second = cur;
                if (m_onPan) m_onPan(delta);
            } else {
                auto itMap = m_touches.begin();
                int idA = itMap->first;
                CCPoint oldA = itMap->second;
                ++itMap;
                int idB = itMap->first;
                CCPoint oldB = itMap->second;

                it->second = cur;
                if (touch->getID() != idA && touch->getID() != idB) return;

                CCPoint newA = (touch->getID() == idA) ? cur : oldA;
                CCPoint newB = (touch->getID() == idB) ? cur : oldB;

                float oldDist = ccpDistance(oldA, oldB);
                float newDist = ccpDistance(newA, newB);
                if (oldDist > 8.f && newDist > 8.f && m_onPinchZoom) {
                    m_onPinchZoom(newDist / oldDist);
                }

                CCPoint oldMid = (oldA + oldB) * 0.5f;
                CCPoint newMid = (newA + newB) * 0.5f;
                CCPoint midDelta = newMid - oldMid;
                if (m_onPan && (std::abs(midDelta.x) > 0.01f || std::abs(midDelta.y) > 0.01f)) {
                    m_onPan(midDelta);
                }
            }
        }

        void ccTouchEnded(CCTouch* touch, CCEvent*) override {
            if (touch) m_touches.erase(touch->getID());
        }

        void ccTouchCancelled(CCTouch* touch, CCEvent*) override {
            if (touch) m_touches.erase(touch->getID());
        }
    };

    class CropBackgroundPopup : public geode::Popup {
    protected:
        std::string m_uncroppedId;
        std::string m_existingCropId;
        std::function<void(bool)> m_onFinished;

        Ref<CCSprite> m_previewSprite;
        Ref<geode::TextInput> m_nameInput;
        Ref<CCLabelBMFont> m_infoLabel;
        CCSize m_frameSize{ 260.f, 146.f };
        float m_baseFitScale = 1.f;
        float m_zoom = 1.f;
        float m_rotationDeg = 0.f;
        CCPoint m_panOffset{ 0.f, 0.f };

        bool init(std::string const& uncroppedId, std::string const& existingCropId, std::string const& initialName, std::function<void(bool)> onFinished) {
            if (!Popup::init(450.f, 290.f)) return false;

            m_uncroppedId = uncroppedId;
            m_existingCropId = existingCropId;
            m_onFinished = std::move(onFinished);
            this->setTitle("Crop Your Background");

            auto const* uncropped = BackgroundManager::get().findUncropped(uncroppedId);
            if (!uncropped) return false;

            auto imgPath = BackgroundManager::get().uncroppedImagePath(*uncropped);
            auto imgStr = imgPath.string();
            auto* srcSpr = CCSprite::create(imgStr.c_str());
            if (!srcSpr || !srcSpr->getTexture()) {
                Notification::create("Could not load uncropped image", NotificationIcon::Error)->show();
                return false;
            }
            m_previewSprite = srcSpr;

            auto winSize = CCDirector::get()->getWinSize();
            float aspect = winSize.height > 1.f ? (winSize.width / winSize.height) : (16.f / 9.f);
            float frameH = 160.f;
            float frameW = frameH * aspect;
            if (frameW > 286.f) {
                frameW = 286.f;
                frameH = frameW / aspect;
            }
            m_frameSize = CCSize{ frameW, frameH };

            auto size = m_mainLayer->getContentSize();
            float frameX = 16.f + (286.f - frameW) * 0.5f;
            float frameY = 72.f + (160.f - frameH) * 0.5f;

            auto* frameBorder = CCScale9Sprite::create("square02b_001.png");
            frameBorder->setContentSize({ frameW + 6.f, frameH + 6.f });
            frameBorder->setColor({ 20, 14, 10 });
            frameBorder->setOpacity(255);
            frameBorder->setPosition({ frameX + frameW * 0.5f, frameY + frameH * 0.5f });
            m_mainLayer->addChild(frameBorder, 1);

            auto* stencil = CCDrawNode::create();
            CCPoint rectPts[4] = {
                { 0.f, 0.f },
                { frameW, 0.f },
                { frameW, frameH },
                { 0.f, frameH }
            };
            ccColor4F white{ 1.f, 1.f, 1.f, 1.f };
            stencil->drawPolygon(rectPts, 4, white, 0.f, white);

            auto* clipper = CCClippingNode::create(stencil);
            clipper->setContentSize(m_frameSize);
            clipper->setAnchorPoint({ 0.f, 0.f });
            clipper->setPosition({ frameX, frameY });
            m_mainLayer->addChild(clipper, 3);

            auto* blackBg = CCLayerColor::create({ 0, 0, 0, 255 }, frameW, frameH);
            clipper->addChild(blackBg, 0);

            auto texSize = srcSpr->getContentSize();
            m_baseFitScale = std::max(frameW / std::max(1.f, texSize.width), frameH / std::max(1.f, texSize.height));
            m_zoom = 1.f;
            m_rotationDeg = 0.f;
            m_panOffset = CCPoint{ 0.f, 0.f };

            srcSpr->setAnchorPoint({ 0.5f, 0.5f });
            clipper->addChild(srcSpr, 2);
            applyTransformToPreview();

            auto* touchLayer = CropTouchLayer::create(
                clipper,
                [this](CCPoint delta) {
                    m_panOffset.x += delta.x;
                    m_panOffset.y += delta.y;
                    applyTransformToPreview();
                },
                [this](float ratio) {
                    m_zoom = std::clamp(m_zoom * ratio, 0.25f, 8.0f);
                    applyTransformToPreview();
                }
            );
            clipper->addChild(touchLayer, 5);

            float panelW = 118.f;
            float panelH = 194.f;
            float panelCenterX = size.width - 70.f;
            float panelCenterY = 152.f;

            auto* panelBg = CCScale9Sprite::create("square02b_001.png");
            panelBg->setContentSize({ panelW, panelH });
            panelBg->setColor({ 86, 46, 22 });
            panelBg->setOpacity(230);
            panelBg->setPosition({ panelCenterX, panelCenterY });
            m_mainLayer->addChild(panelBg, 2);

            auto* toolMenu = CCMenu::create();
            toolMenu->setPosition({ 0.f, 0.f });
            m_mainLayer->addChild(toolMenu, 6);

            auto addSectionLabel = [&](char const* title, float y) {
                auto* lbl = CCLabelBMFont::create(title, "goldFont.fnt");
                lbl->setScale(0.40f);
                lbl->setPosition({ panelCenterX, y });
                m_mainLayer->addChild(lbl, 5);
            };

            addSectionLabel("Zoom", 237.f);
            auto* zoomInVis = createSpriteOrTextButton("zoom-in.png"_spr, "+", "GJ_button_01.png", 23.f, 0.48f);
            auto* zoomInBtn = CCMenuItemSpriteExtra::create(zoomInVis, this, menu_selector(CropBackgroundPopup::onZoomIn));
            zoomInBtn->setPosition({ panelCenterX - 20.f, 217.f });
            toolMenu->addChild(zoomInBtn);

            auto* zoomOutVis = createSpriteOrTextButton("zoom-out.png"_spr, "-", "GJ_button_06.png", 23.f, 0.48f);
            auto* zoomOutBtn = CCMenuItemSpriteExtra::create(zoomOutVis, this, menu_selector(CropBackgroundPopup::onZoomOut));
            zoomOutBtn->setPosition({ panelCenterX + 20.f, 217.f });
            toolMenu->addChild(zoomOutBtn);

            addSectionLabel("Rotate", 193.f);
            auto* rotLVis = createSpriteOrTextButton("undo.png"_spr, "-90", "GJ_button_05.png", 23.f, 0.44f);
            auto* rotLBtn = CCMenuItemSpriteExtra::create(rotLVis, this, menu_selector(CropBackgroundPopup::onRotLeft90));
            rotLBtn->setPosition({ panelCenterX - 20.f, 173.f });
            toolMenu->addChild(rotLBtn);

            auto* rotRVis = createSpriteOrTextButton("redo.png"_spr, "+90", "GJ_button_05.png", 23.f, 0.44f);
            auto* rotRBtn = CCMenuItemSpriteExtra::create(rotRVis, this, menu_selector(CropBackgroundPopup::onRotRight90));
            rotRBtn->setPosition({ panelCenterX + 20.f, 173.f });
            toolMenu->addChild(rotRBtn);

            auto* rot5Spr = ButtonSprite::create("+5 deg", "goldFont.fnt", "GJ_button_04.png", 0.7f);
            rot5Spr->setScale(0.38f);
            auto* rot5Btn = CCMenuItemSpriteExtra::create(rot5Spr, this, menu_selector(CropBackgroundPopup::onRotFine));
            rot5Btn->setPosition({ panelCenterX - 22.f, 151.f });
            toolMenu->addChild(rot5Btn);

            auto* resetSpr = ButtonSprite::create("Reset", "goldFont.fnt", "GJ_button_04.png", 0.7f);
            resetSpr->setScale(0.38f);
            auto* resetBtn = CCMenuItemSpriteExtra::create(resetSpr, this, menu_selector(CropBackgroundPopup::onResetView));
            resetBtn->setPosition({ panelCenterX + 22.f, 151.f });
            toolMenu->addChild(resetBtn);

            addSectionLabel("Move", 131.f);
            float dpadCenterX = panelCenterX;
            float dpadTopY = 109.f;
            float dpadBotY = 82.f;
            float dpadStepX = 27.f;

            auto* upBtn = CCMenuItemSpriteExtra::create(createDpadKeySprite(0.f), this, menu_selector(CropBackgroundPopup::onMoveUp));
            upBtn->setPosition({ dpadCenterX, dpadTopY });
            toolMenu->addChild(upBtn);

            auto* leftBtn = CCMenuItemSpriteExtra::create(createDpadKeySprite(-90.f), this, menu_selector(CropBackgroundPopup::onMoveLeft));
            leftBtn->setPosition({ dpadCenterX - dpadStepX, dpadBotY });
            toolMenu->addChild(leftBtn);

            auto* downBtn = CCMenuItemSpriteExtra::create(createDpadKeySprite(180.f), this, menu_selector(CropBackgroundPopup::onMoveDown));
            downBtn->setPosition({ dpadCenterX, dpadBotY });
            toolMenu->addChild(downBtn);

            auto* rightBtn = CCMenuItemSpriteExtra::create(createDpadKeySprite(90.f), this, menu_selector(CropBackgroundPopup::onMoveRight));
            rightBtn->setPosition({ dpadCenterX + dpadStepX, dpadBotY });
            toolMenu->addChild(rightBtn);

            auto* infoLbl = CCLabelBMFont::create("", "chatFont.fnt");
            infoLbl->setScale(0.54f);
            infoLbl->setColor({ 255, 235, 195 });
            infoLbl->setPosition({ frameX + frameW * 0.5f, 56.f });
            m_mainLayer->addChild(infoLbl, 4);
            m_infoLabel = infoLbl;
            updateInfoLabel();

            auto* nameLbl = CCLabelBMFont::create("Name:", "goldFont.fnt");
            nameLbl->setScale(0.45f);
            nameLbl->setAnchorPoint({ 0.f, 0.5f });
            nameLbl->setPosition({ 18.f, 28.f });
            m_mainLayer->addChild(nameLbl, 5);

            auto* nameInput = geode::TextInput::create(200.f, "Cropped Background Name");
            nameInput->setCommonFilter(CommonFilter::Any);
            nameInput->setScale(0.84f);
            nameInput->setString(initialName.empty() ? uncropped->name : initialName, false);
            nameInput->setPosition({ 148.f, 28.f });
            m_mainLayer->addChild(nameInput, 5);
            m_nameInput = nameInput;

            auto* bottomMenu = CCMenu::create();
            bottomMenu->setPosition({ 0.f, 0.f });
            m_mainLayer->addChild(bottomMenu, 6);

            auto* cancelSpr = ButtonSprite::create("Cancel", "goldFont.fnt", "GJ_button_06.png", 0.8f);
            cancelSpr->setScale(0.68f);
            auto* cancelBtn = CCMenuItemSpriteExtra::create(cancelSpr, this, menu_selector(CropBackgroundPopup::onCancel));
            cancelBtn->setPosition({ size.width - 122.f, 28.f });
            bottomMenu->addChild(cancelBtn);

            auto* cropSpr = ButtonSprite::create("Crop", "goldFont.fnt", "GJ_button_01.png", 0.8f);
            cropSpr->setScale(0.68f);
            auto* cropBtn = CCMenuItemSpriteExtra::create(cropSpr, this, menu_selector(CropBackgroundPopup::onDoCrop));
            cropBtn->setPosition({ size.width - 50.f, 28.f });
            bottomMenu->addChild(cropBtn);

            return true;
        }

        void applyTransformToPreview() {
            if (!m_previewSprite) return;
            m_previewSprite->setPosition({
                m_frameSize.width * 0.5f + m_panOffset.x,
                m_frameSize.height * 0.5f + m_panOffset.y
            });
            m_previewSprite->setScale(m_baseFitScale * m_zoom);
            m_previewSprite->setRotation(m_rotationDeg);
            updateInfoLabel();
        }

        void updateInfoLabel() {
            if (!m_infoLabel) return;
            m_infoLabel->setString(fmt::format("Drag to pan | Pinch or buttons to zoom ({:.0f}%) | Rot: {:.0f} deg", m_zoom * 100.f, m_rotationDeg).c_str());
        }

        void onZoomIn(CCObject*) {
            m_zoom = std::clamp(m_zoom * 1.15f, 0.25f, 8.0f);
            applyTransformToPreview();
        }

        void onZoomOut(CCObject*) {
            m_zoom = std::clamp(m_zoom / 1.15f, 0.25f, 8.0f);
            applyTransformToPreview();
        }

        void onRotLeft90(CCObject*) {
            m_rotationDeg = std::fmod(m_rotationDeg - 90.f, 360.f);
            applyTransformToPreview();
        }

        void onRotRight90(CCObject*) {
            m_rotationDeg = std::fmod(m_rotationDeg + 90.f, 360.f);
            applyTransformToPreview();
        }

        void onRotFine(CCObject*) {
            m_rotationDeg = std::fmod(m_rotationDeg + 5.f, 360.f);
            applyTransformToPreview();
        }

        void onResetView(CCObject*) {
            m_zoom = 1.f;
            m_rotationDeg = 0.f;
            m_panOffset = CCPoint{ 0.f, 0.f };
            applyTransformToPreview();
        }

        void onMoveUp(CCObject*) {
            m_panOffset.y += 8.f;
            applyTransformToPreview();
        }

        void onMoveDown(CCObject*) {
            m_panOffset.y -= 8.f;
            applyTransformToPreview();
        }

        void onMoveLeft(CCObject*) {
            m_panOffset.x -= 8.f;
            applyTransformToPreview();
        }

        void onMoveRight(CCObject*) {
            m_panOffset.x += 8.f;
            applyTransformToPreview();
        }

        void onCancel(CCObject*) {
            if (m_onFinished) m_onFinished(false);
            this->onClose(nullptr);
        }

        void onDoCrop(CCObject*) {
            if (!m_previewSprite) return;
            std::string cropName = m_nameInput ? m_nameInput->getString() : "";
            if (cropName.empty()) {
                if (auto const* u = BackgroundManager::get().findUncropped(m_uncroppedId)) {
                    cropName = u->name;
                } else {
                    cropName = "Cropped Background";
                }
            }

            bool ok = BackgroundManager::get().saveCroppedFromRender(
                m_existingCropId,
                m_uncroppedId,
                cropName,
                m_previewSprite.data(),
                m_frameSize,
                m_panOffset,
                m_baseFitScale * m_zoom,
                m_rotationDeg
            );

            if (!ok) {
                Notification::create("Failed to save cropped background", NotificationIcon::Error)->show();
                return;
            }

            Notification::create("Saved cropped background!", NotificationIcon::Success)->show();
            if (m_onFinished) m_onFinished(true);
            this->onClose(nullptr);
        }

    public:
        static CropBackgroundPopup* create(std::string const& uncroppedId, std::string const& existingCropId, std::string const& initialName, std::function<void(bool)> onFinished) {
            auto* ret = new CropBackgroundPopup();
            if (ret && ret->init(uncroppedId, existingCropId, initialName, std::move(onFinished))) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }
    };

    class PickCroppedBgPopup : public geode::Popup {
    protected:
        std::function<void(std::string const&)> m_onPick;
        Ref<geode::ScrollLayer> m_scroll;

        bool init(std::function<void(std::string const&)> onPick) {
            if (!Popup::init(340.f, 240.f)) return false;
            m_onPick = std::move(onPick);
            this->setTitle("Select Cropped Background");

            auto size = m_mainLayer->getContentSize();
            float listW = size.width - 26.f;
            float listH = 158.f;

            auto* hdrLbl = CCLabelBMFont::create("Cropped Backgrounds", "goldFont.fnt");
            hdrLbl->setScale(0.38f);
            hdrLbl->setAnchorPoint({ 0.f, 0.5f });
            hdrLbl->setPosition({ 18.f, 190.f });
            m_mainLayer->addChild(hdrLbl, 3);

            auto* actLbl = CCLabelBMFont::create("Action", "goldFont.fnt");
            actLbl->setScale(0.38f);
            actLbl->setAnchorPoint({ 1.f, 0.5f });
            actLbl->setPosition({ size.width - 22.f, 190.f });
            m_mainLayer->addChild(actLbl, 3);

            auto* bg = CCScale9Sprite::create("square02b_001.png");
            bg->setContentSize({ listW, listH });
            bg->setColor({ 86, 46, 22 });
            bg->setOpacity(240);
            bg->setPosition({ size.width * 0.5f, 20.f + listH * 0.5f });
            m_mainLayer->addChild(bg, 1);

            m_scroll = createContainedScroll(m_mainLayer, { listW - 8.f, listH - 8.f }, { 17.f, 24.f }, 3);
            populate();
            return true;
        }

        void populate() {
            auto* content = m_scroll->m_contentLayer;
            content->removeAllChildrenWithCleanup(true);

            auto const& crops = BackgroundManager::get().croppedList();
            auto scrollSize = m_scroll->getContentSize();
            float rowW = scrollSize.width - 4.f;
            float rowH = 34.f;
            float gap = 3.f;
            float totalH = gap + static_cast<float>(crops.size()) * (rowH + gap);
            float contentH = std::max(scrollSize.height, totalH);
            content->setContentSize({ scrollSize.width, contentH });

            if (crops.empty()) {
                auto* lbl = CCLabelBMFont::create("No cropped backgrounds yet!", "bigFont.fnt");
                lbl->setScale(0.36f);
                lbl->setPosition({ scrollSize.width * 0.5f, contentH * 0.5f });
                content->addChild(lbl);
            } else {
                float curY = contentH - gap;
                for (size_t i = 0; i < crops.size(); ++i) {
                    auto const& c = crops[i];
                    curY -= rowH;

                    auto* row = CCNode::create();
                    row->ignoreAnchorPointForPosition(false);
                    row->setAnchorPoint({ 0.f, 0.f });
                    row->setContentSize({ rowW, rowH });
                    row->setPosition({ 2.f, curY });

                    auto* card = CCScale9Sprite::create("square02b_001.png");
                    card->setContentSize({ rowW, rowH });
                    card->setColor((i % 2 == 0) ? ccColor3B{ 156, 84, 42 } : ccColor3B{ 136, 72, 34 });
                    card->setOpacity(245);
                    card->setPosition({ rowW * 0.5f, rowH * 0.5f });
                    row->addChild(card, 0);

                    auto* thumb = createThumbNode(
                        BackgroundManager::get().croppedThumbPath(c),
                        BackgroundManager::get().croppedImagePath(c),
                        { 42.f, 24.f }
                    );
                    thumb->setPosition({ 25.f, rowH * 0.5f });
                    row->addChild(thumb, 2);

                    auto* nameLbl = CCLabelBMFont::create(c.name.c_str(), "bigFont.fnt");
                    nameLbl->setAnchorPoint({ 0.f, 0.5f });
                    nameLbl->limitLabelWidth(165.f, 0.36f, 0.14f);
                    nameLbl->setPosition({ 52.f, rowH * 0.5f });
                    row->addChild(nameLbl, 2);

                    auto* rMenu = CCMenu::create();
                    rMenu->setPosition({ 0.f, 0.f });
                    row->addChild(rMenu, 3);

                    auto* addSpr = ButtonSprite::create("Add", "goldFont.fnt", "GJ_button_01.png", 0.7f);
                    addSpr->setScale(0.48f);
                    auto* addBtn = CCMenuItemSpriteExtra::create(addSpr, this, menu_selector(PickCroppedBgPopup::onChoose));
                    addBtn->setUserObject("crop-id"_spr, CCString::create(c.id));
                    addBtn->setPosition({ rowW - 28.f, rowH * 0.5f });
                    rMenu->addChild(addBtn);

                    content->addChild(row);
                    curY -= gap;
                }
            }

            content->setPosition({ 0.f, scrollSize.height - contentH });
            m_scroll->moveToTop();
        }

        void onChoose(CCObject* sender) {
            auto* node = typeinfo_cast<CCNode*>(sender);
            if (!node) return;
            auto* idStr = typeinfo_cast<CCString*>(node->getUserObject("crop-id"_spr));
            if (!idStr) return;
            if (m_onPick) m_onPick(idStr->getCString());
            this->onClose(nullptr);
        }

    public:
        static PickCroppedBgPopup* create(std::function<void(std::string const&)> onPick) {
            auto* ret = new PickCroppedBgPopup();
            if (ret && ret->init(std::move(onPick))) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }
    };

    class SpotPoolPopup : public geode::Popup {
    protected:
        std::string m_spotKey;
        std::string m_spotTitle;
        SpotPoolConfig m_pool;
        std::function<void()> m_onChanged;

        Ref<geode::ScrollLayer> m_scroll;
        std::vector<Ref<geode::TextInput>> m_weightInputs;

        bool init(std::string const& spotKey, std::string const& spotTitle, std::function<void()> onChanged) {
            if (!Popup::init(410.f, 266.f)) return false;
            m_spotKey = spotKey;
            m_spotTitle = spotTitle;
            m_onChanged = std::move(onChanged);
            m_pool = BackgroundManager::get().getSpotConfig(spotKey);
            this->setTitle(fmt::format("{} Pool", spotTitle));

            auto size = m_mainLayer->getContentSize();
            float listW = size.width - 26.f;
            float listH = 158.f;

            float hdrY = 212.f;
            auto addHdr = [&](char const* txt, float x, CCPoint anchor) {
                auto* lbl = CCLabelBMFont::create(txt, "goldFont.fnt");
                lbl->setScale(0.36f);
                lbl->setAnchorPoint(anchor);
                lbl->setPosition({ x, hdrY });
                m_mainLayer->addChild(lbl, 4);
            };
            addHdr("Background", 20.f, { 0.f, 0.5f });
            addHdr("Weight %", size.width - 134.f, { 0.5f, 0.5f });
            addHdr("Tint", size.width - 66.f, { 0.5f, 0.5f });
            addHdr("Del", size.width - 28.f, { 0.5f, 0.5f });

            auto* bg = CCScale9Sprite::create("square02b_001.png");
            bg->setContentSize({ listW, listH });
            bg->setColor({ 86, 46, 22 });
            bg->setOpacity(240);
            bg->setPosition({ size.width * 0.5f, 44.f + listH * 0.5f });
            m_mainLayer->addChild(bg, 1);

            m_scroll = createContainedScroll(m_mainLayer, { listW - 8.f, listH - 8.f }, { 17.f, 48.f }, 3);

            auto* bottomMenu = CCMenu::create();
            bottomMenu->setPosition({ 0.f, 0.f });
            m_mainLayer->addChild(bottomMenu, 5);

            auto* addSpr = ButtonSprite::create("Add Background", "goldFont.fnt", "GJ_button_01.png", 0.8f);
            addSpr->setScale(0.58f);
            auto* addBtn = CCMenuItemSpriteExtra::create(addSpr, this, menu_selector(SpotPoolPopup::onAddEntry));
            addBtn->setPosition({ 92.f, 22.f });
            bottomMenu->addChild(addBtn);

            auto* clearSpr = ButtonSprite::create("Clear Spot", "goldFont.fnt", "GJ_button_06.png", 0.8f);
            clearSpr->setScale(0.58f);
            auto* clearBtn = CCMenuItemSpriteExtra::create(clearSpr, this, menu_selector(SpotPoolPopup::onClearSpot));
            clearBtn->setPosition({ size.width * 0.5f + 24.f, 22.f });
            bottomMenu->addChild(clearBtn);

            auto* saveSpr = ButtonSprite::create("Save", "goldFont.fnt", "GJ_button_02.png", 0.8f);
            saveSpr->setScale(0.62f);
            auto* saveBtn = CCMenuItemSpriteExtra::create(saveSpr, this, menu_selector(SpotPoolPopup::onSavePool));
            saveBtn->setPosition({ size.width - 54.f, 22.f });
            bottomMenu->addChild(saveBtn);

            rebuildRows();
            return true;
        }

        void syncWeightsFromInputs() {
            if (m_pool.entries.size() <= 1) {
                if (!m_pool.entries.empty()) m_pool.entries[0].weight = 100.0;
                return;
            }
            for (size_t i = 0; i < m_pool.entries.size() && i < m_weightInputs.size(); ++i) {
                if (!m_weightInputs[i]) continue;
                auto s = m_weightInputs[i]->getString();
                if (auto val = geode::utils::numFromString<double>(s)) {
                    double clamped = std::clamp(val.unwrap(), 0.01, 10000.0);
                    m_pool.entries[i].weight = std::round(clamped * 100.0) / 100.0;
                }
            }
        }

        void rebuildRows() {
            m_weightInputs.clear();
            auto* content = m_scroll->m_contentLayer;
            content->removeAllChildrenWithCleanup(true);

            auto scrollSize = m_scroll->getContentSize();
            float rowW = scrollSize.width - 4.f;
            float rowH = 38.f;
            float gap = 3.f;
            float totalH = gap + static_cast<float>(m_pool.entries.size()) * (rowH + gap);
            float contentH = std::max(scrollSize.height, totalH);
            content->setContentSize({ scrollSize.width, contentH });

            if (m_pool.entries.empty()) {
                auto* lbl = CCLabelBMFont::create("Using Default (Global) - tap Add Background", "bigFont.fnt");
                lbl->setScale(0.32f);
                lbl->setPosition({ scrollSize.width * 0.5f, contentH * 0.5f });
                content->addChild(lbl);
            } else {
                bool singleEntry = m_pool.entries.size() == 1;
                if (singleEntry) m_pool.entries[0].weight = 100.0;

                float curY = contentH - gap;
                for (size_t i = 0; i < m_pool.entries.size(); ++i) {
                    auto const& e = m_pool.entries[i];
                    auto const* crop = BackgroundManager::get().findCropped(e.croppedId);
                    curY -= rowH;

                    auto* row = CCNode::create();
                    row->ignoreAnchorPointForPosition(false);
                    row->setAnchorPoint({ 0.f, 0.f });
                    row->setContentSize({ rowW, rowH });
                    row->setPosition({ 2.f, curY });

                    auto* card = CCScale9Sprite::create("square02b_001.png");
                    card->setContentSize({ rowW, rowH });
                    card->setColor((i % 2 == 0) ? ccColor3B{ 156, 84, 42 } : ccColor3B{ 136, 72, 34 });
                    card->setOpacity(245);
                    card->setPosition({ rowW * 0.5f, rowH * 0.5f });
                    row->addChild(card, 0);

                    if (crop) {
                        auto* thumb = createThumbNode(
                            BackgroundManager::get().croppedThumbPath(*crop),
                            BackgroundManager::get().croppedImagePath(*crop),
                            { 46.f, 26.f }
                        );
                        thumb->setPosition({ 27.f, rowH * 0.5f });
                        row->addChild(thumb, 2);
                    }

                    auto* nameLbl = CCLabelBMFont::create(crop ? crop->name.c_str() : "Missing", "bigFont.fnt");
                    nameLbl->setAnchorPoint({ 0.f, 0.5f });
                    nameLbl->limitLabelWidth(118.f, 0.34f, 0.14f);
                    nameLbl->setPosition({ 56.f, rowH * 0.5f });
                    row->addChild(nameLbl, 2);

                    auto* weightInput = geode::TextInput::create(70.f, "100.00");
                    weightInput->setCommonFilter(CommonFilter::Float);
                    weightInput->setScale(0.66f);
                    weightInput->setString(singleEntry ? "100" : fmt::format("{:.2f}", e.weight), false);
                    weightInput->setEnabled(!singleEntry);
                    weightInput->setPosition({ rowW - 122.f, rowH * 0.5f });
                    row->addChild(weightInput, 3);
                    m_weightInputs.push_back(weightInput);

                    auto* pctLbl = CCLabelBMFont::create("%", "bigFont.fnt");
                    pctLbl->setScale(0.32f);
                    pctLbl->setPosition({ rowW - 90.f, rowH * 0.5f });
                    row->addChild(pctLbl, 3);

                    auto* swatchBorder = CCLayerColor::create({ 0, 0, 0, 220 }, 12.f, 12.f);
                    swatchBorder->ignoreAnchorPointForPosition(false);
                    swatchBorder->setAnchorPoint({ 0.5f, 0.5f });
                    swatchBorder->setPosition({ rowW - 70.f, rowH * 0.5f });
                    auto* swatchFill = CCLayerColor::create({ e.colorR, e.colorG, e.colorB, 255 }, 10.f, 10.f);
                    swatchFill->setPosition({ 1.f, 1.f });
                    swatchBorder->addChild(swatchFill);
                    row->addChild(swatchBorder, 3);

                    auto* rMenu = CCMenu::create();
                    rMenu->setPosition({ 0.f, 0.f });
                    row->addChild(rMenu, 4);

                    CCNode* colorVis = nullptr;
                    if (auto* customColorSpr = CCSprite::create("color.png"_spr)) {
                        geode::cocos::limitNodeSize(customColorSpr, { 22.f, 22.f }, 1.f, 0.05f);
                        colorVis = customColorSpr;
                    } else {
                        auto* border = CCLayerColor::create({ 0, 0, 0, 220 }, 20.f, 20.f);
                        auto* fill = CCLayerColor::create({ e.colorR, e.colorG, e.colorB, 255 }, 16.f, 16.f);
                        fill->setPosition({ 2.f, 2.f });
                        border->addChild(fill);
                        colorVis = border;
                    }
                    auto* colorBtn = CCMenuItemSpriteExtra::create(colorVis, this, menu_selector(SpotPoolPopup::onPickColor));
                    colorBtn->setTag(static_cast<int>(i));
                    colorBtn->setPosition({ rowW - 48.f, rowH * 0.5f });
                    rMenu->addChild(colorBtn);

                    auto* delSpr = CCSprite::createWithSpriteFrameName("GJ_deleteIcon_001.png");
                    delSpr->setScale(0.60f);
                    auto* delBtn = CCMenuItemSpriteExtra::create(delSpr, this, menu_selector(SpotPoolPopup::onRemoveEntry));
                    delBtn->setTag(static_cast<int>(i));
                    delBtn->setPosition({ rowW - 18.f, rowH * 0.5f });
                    rMenu->addChild(delBtn);

                    content->addChild(row);
                    curY -= gap;
                }
            }

            content->setPosition({ 0.f, scrollSize.height - contentH });
            m_scroll->moveToTop();
        }

        void onAddEntry(CCObject*) {
            syncWeightsFromInputs();
            if (auto* picker = PickCroppedBgPopup::create([self = WeakRef(this)](std::string const& cropId) {
                auto locked = self.lock();
                if (!locked) return;
                SpotBgEntry entry;
                entry.croppedId = cropId;
                entry.weight = locked->m_pool.entries.empty() ? 100.0 : 50.0;
                locked->m_pool.entries.push_back(entry);
                locked->rebuildRows();
            })) {
                picker->show();
            }
        }

        void onPickColor(CCObject* sender) {
            syncWeightsFromInputs();
            int idx = sender->getTag();
            if (idx < 0 || idx >= static_cast<int>(m_pool.entries.size())) return;
            auto& entry = m_pool.entries[idx];
            ccColor3B cur{ entry.colorR, entry.colorG, entry.colorB };
            if (auto* picker = BgColorPickPopup::create(cur, [self = WeakRef(this), idx](ccColor3B c) {
                auto locked = self.lock();
                if (!locked || idx >= static_cast<int>(locked->m_pool.entries.size())) return;
                locked->m_pool.entries[idx].colorR = c.r;
                locked->m_pool.entries[idx].colorG = c.g;
                locked->m_pool.entries[idx].colorB = c.b;
                locked->rebuildRows();
            })) {
                picker->show();
            }
        }

        void onRemoveEntry(CCObject* sender) {
            syncWeightsFromInputs();
            int idx = sender->getTag();
            if (idx < 0 || idx >= static_cast<int>(m_pool.entries.size())) return;
            m_pool.entries.erase(m_pool.entries.begin() + idx);
            rebuildRows();
        }

        void onClearSpot(CCObject*) {
            m_pool.entries.clear();
            BackgroundManager::get().clearSpotConfig(m_spotKey);
            BackgroundManager::get().refreshOpenScenes();
            if (m_onChanged) m_onChanged();
            rebuildRows();
        }

        void onSavePool(CCObject*) {
            syncWeightsFromInputs();
            BackgroundManager::get().setSpotConfig(m_spotKey, m_pool);
            BackgroundManager::get().refreshOpenScenes();
            if (m_onChanged) m_onChanged();
            this->onClose(nullptr);
        }

    public:
        static SpotPoolPopup* create(std::string const& spotKey, std::string const& spotTitle, std::function<void()> onChanged) {
            auto* ret = new SpotPoolPopup();
            if (ret && ret->init(spotKey, spotTitle, std::move(onChanged))) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }
    };

    class AdvancedBgSpotsPopup : public geode::Popup {
    protected:
        Ref<geode::ScrollLayer> m_scroll;

        bool init() {
            if (!Popup::init(388.f, 268.f)) return false;
            this->setTitle("Advanced Background Options");

            auto size = m_mainLayer->getContentSize();
            float listW = size.width - 26.f;
            float listH = 180.f;

            float hdrY = 214.f;
            auto addHdr = [&](char const* txt, float x, CCPoint anchor) {
                auto* lbl = CCLabelBMFont::create(txt, "goldFont.fnt");
                lbl->setScale(0.36f);
                lbl->setAnchorPoint(anchor);
                lbl->setPosition({ x, hdrY });
                m_mainLayer->addChild(lbl, 4);
            };
            addHdr("Menu / Screen", 22.f, { 0.f, 0.5f });
            addHdr("Pool Status", size.width - 102.f, { 1.f, 0.5f });
            addHdr("Configure", size.width - 42.f, { 0.5f, 0.5f });

            auto* bg = CCScale9Sprite::create("square02b_001.png");
            bg->setContentSize({ listW, listH });
            bg->setColor({ 86, 46, 22 });
            bg->setOpacity(240);
            bg->setPosition({ size.width * 0.5f, 20.f + listH * 0.5f });
            m_mainLayer->addChild(bg, 1);

            m_scroll = createContainedScroll(m_mainLayer, { listW - 8.f, listH - 8.f }, { 17.f, 24.f }, 3);
            rebuildList();
            return true;
        }

        void rebuildList() {
            auto* content = m_scroll->m_contentLayer;
            content->removeAllChildrenWithCleanup(true);

            auto const& spots = BackgroundManager::spotDefinitions();
            auto scrollSize = m_scroll->getContentSize();
            float rowW = scrollSize.width - 4.f;
            float rowH = 30.f;
            float gap = 3.f;
            float totalH = gap + static_cast<float>(spots.size()) * (rowH + gap);
            float contentH = std::max(scrollSize.height, totalH);
            content->setContentSize({ scrollSize.width, contentH });

            float curY = contentH - gap;
            for (size_t i = 0; i < spots.size(); ++i) {
                auto const& s = spots[i];
                curY -= rowH;

                auto* row = CCNode::create();
                row->ignoreAnchorPointForPosition(false);
                row->setAnchorPoint({ 0.f, 0.f });
                row->setContentSize({ rowW, rowH });
                row->setPosition({ 2.f, curY });

                auto* card = CCScale9Sprite::create("square02b_001.png");
                card->setContentSize({ rowW, rowH });
                card->setColor((i % 2 == 0) ? ccColor3B{ 156, 84, 42 } : ccColor3B{ 136, 72, 34 });
                card->setOpacity(245);
                card->setPosition({ rowW * 0.5f, rowH * 0.5f });
                row->addChild(card, 0);

                auto* nameLbl = CCLabelBMFont::create(s.displayName, "bigFont.fnt");
                nameLbl->setAnchorPoint({ 0.f, 0.5f });
                nameLbl->limitLabelWidth(155.f, 0.36f, 0.14f);
                nameLbl->setPosition({ 10.f, rowH * 0.5f });
                row->addChild(nameLbl, 2);

                auto pool = BackgroundManager::get().getSpotConfig(s.key);
                std::string summary = pool.entries.empty()
                    ? "Global / Default"
                    : fmt::format("{} custom", pool.entries.size());

                auto* sumLbl = CCLabelBMFont::create(summary.c_str(), "goldFont.fnt");
                sumLbl->setAnchorPoint({ 1.f, 0.5f });
                sumLbl->setScale(0.35f);
                sumLbl->setColor(pool.entries.empty() ? ccColor3B{ 225, 215, 200 } : ccColor3B{ 165, 255, 165 });
                sumLbl->setPosition({ rowW - 78.f, rowH * 0.5f });
                row->addChild(sumLbl, 2);

                auto* rMenu = CCMenu::create();
                rMenu->setPosition({ 0.f, 0.f });
                row->addChild(rMenu, 3);

                auto* editSpr = ButtonSprite::create("Edit", "goldFont.fnt", "GJ_button_01.png", 0.7f);
                editSpr->setScale(0.46f);
                auto* editBtn = CCMenuItemSpriteExtra::create(editSpr, this, menu_selector(AdvancedBgSpotsPopup::onEditSpot));
                editBtn->setTag(static_cast<int>(i));
                editBtn->setPosition({ rowW - 34.f, rowH * 0.5f });
                rMenu->addChild(editBtn);

                content->addChild(row);
                curY -= gap;
            }

            content->setPosition({ 0.f, scrollSize.height - contentH });
            m_scroll->moveToTop();
        }

        void onEditSpot(CCObject* sender) {
            int idx = sender->getTag();
            auto const& spots = BackgroundManager::spotDefinitions();
            if (idx < 0 || idx >= static_cast<int>(spots.size())) return;
            auto const& s = spots[idx];

            if (auto* popup = SpotPoolPopup::create(s.key, s.displayName, [self = WeakRef(this)]() {
                if (auto locked = self.lock()) {
                    locked->rebuildList();
                }
            })) {
                popup->show();
            }
        }

    public:
        static AdvancedBgSpotsPopup* create() {
            auto* ret = new AdvancedBgSpotsPopup();
            if (ret && ret->init()) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }
    };

    class MenuBackgroundsPopup : public geode::Popup {
    protected:
        bool m_showingCropped = true;
        int m_page = 0;
        std::string m_searchQuery;

        Ref<CCMenuItemSpriteExtra> m_croppedTabBtn;
        Ref<CCMenuItemSpriteExtra> m_uncroppedTabBtn;
        Ref<geode::TextInput> m_searchInput;
        Ref<geode::ScrollLayer> m_scroll;
        Ref<CCLabelBMFont> m_colLeftLabel;
        Ref<CCLabelBMFont> m_colMidLabel;
        Ref<CCLabelBMFont> m_colRightLabel;
        Ref<CCLabelBMFont> m_pageLabel;
        Ref<CCLabelBMFont> m_perPageLabel;
        Ref<CCMenuItemSpriteExtra> m_prevPageBtn;
        Ref<CCMenuItemSpriteExtra> m_nextPageBtn;

        bool init() {
            if (!Popup::init(460.f, 296.f)) return false;
            this->setTitle("Menu Backgrounds");

            BackgroundManager::get().ensureLoaded();

            auto size = m_mainLayer->getContentSize();
            auto* topMenu = CCMenu::create();
            topMenu->setPosition({ 0.f, 0.f });
            m_mainLayer->addChild(topMenu, 6);

            float topY = size.height - 46.f;

            auto* cropTabSpr = ButtonSprite::create("Cropped", "goldFont.fnt", "GJ_button_02.png", 0.8f);
            cropTabSpr->setScale(0.56f);
            auto* cropTabBtn = CCMenuItemSpriteExtra::create(cropTabSpr, this, menu_selector(MenuBackgroundsPopup::onTabCropped));
            cropTabBtn->setPosition({ 56.f, topY });
            topMenu->addChild(cropTabBtn);
            m_croppedTabBtn = cropTabBtn;

            auto* uncropTabSpr = ButtonSprite::create("Uncropped", "goldFont.fnt", "GJ_button_05.png", 0.8f);
            uncropTabSpr->setScale(0.56f);
            auto* uncropTabBtn = CCMenuItemSpriteExtra::create(uncropTabSpr, this, menu_selector(MenuBackgroundsPopup::onTabUncropped));
            uncropTabBtn->setPosition({ 134.f, topY });
            topMenu->addChild(uncropTabBtn);
            m_uncroppedTabBtn = uncropTabBtn;

            auto* searchInput = geode::TextInput::create(205.f, "Search backgrounds...");
            searchInput->setCommonFilter(CommonFilter::Any);
            searchInput->setScale(0.75f);
            searchInput->setPosition({ 304.f, topY });
            searchInput->setCallback([this](std::string const& txt) {
                m_searchQuery = txt;
                m_page = 0;
                rebuildList();
            });
            m_mainLayer->addChild(searchInput, 6);
            m_searchInput = searchInput;

            auto* clearSpr = CCSprite::createWithSpriteFrameName("GJ_deleteIcon_001.png");
            clearSpr->setScale(0.62f);
            auto* clearBtn = CCMenuItemSpriteExtra::create(clearSpr, this, menu_selector(MenuBackgroundsPopup::onClearSearch));
            clearBtn->setPosition({ size.width - 28.f, topY });
            topMenu->addChild(clearBtn);

            float hdrY = 230.f;
            auto* colLeft = CCLabelBMFont::create("Preview / Name", "goldFont.fnt");
            colLeft->setScale(0.35f);
            colLeft->setAnchorPoint({ 0.f, 0.5f });
            colLeft->setPosition({ 20.f, hdrY });
            m_mainLayer->addChild(colLeft, 4);
            m_colLeftLabel = colLeft;

            auto* colMid = CCLabelBMFont::create("Global BG", "goldFont.fnt");
            colMid->setScale(0.35f);
            colMid->setAnchorPoint({ 0.5f, 0.5f });
            colMid->setPosition({ size.width - 156.f, hdrY });
            m_mainLayer->addChild(colMid, 4);
            m_colMidLabel = colMid;

            auto* colRight = CCLabelBMFont::create("Actions", "goldFont.fnt");
            colRight->setScale(0.35f);
            colRight->setAnchorPoint({ 0.5f, 0.5f });
            colRight->setPosition({ size.width - 76.f, hdrY });
            m_mainLayer->addChild(colRight, 4);
            m_colRightLabel = colRight;

            float listW = size.width - 28.f;
            float listH = 152.f;
            float listX = 14.f;
            float listY = 70.f;

            auto* listBg = CCScale9Sprite::create("square02b_001.png");
            listBg->setContentSize({ listW, listH });
            listBg->setColor({ 86, 46, 22 });
            listBg->setOpacity(240);
            listBg->setPosition({ size.width * 0.5f, listY + listH * 0.5f });
            m_mainLayer->addChild(listBg, 1);

            m_scroll = createContainedScroll(m_mainLayer, { listW - 8.f, listH - 8.f }, { listX + 4.f, listY + 4.f }, 3);

            auto* navMenu = CCMenu::create();
            navMenu->setPosition({ 0.f, 0.f });
            m_mainLayer->addChild(navMenu, 6);

            float pageY = 53.f;

            auto* prevSpr = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
            prevSpr->setScale(0.55f);
            auto* prevBtn = CCMenuItemSpriteExtra::create(prevSpr, this, menu_selector(MenuBackgroundsPopup::onPrevPage));
            prevBtn->setPosition({ 34.f, pageY });
            navMenu->addChild(prevBtn);
            m_prevPageBtn = prevBtn;

            auto* pageLbl = CCLabelBMFont::create("Page 1/1", "goldFont.fnt");
            pageLbl->setScale(0.45f);
            pageLbl->setPosition({ 82.f, pageY });
            m_mainLayer->addChild(pageLbl, 6);
            m_pageLabel = pageLbl;

            auto* nextSpr = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
            nextSpr->setFlipX(true);
            nextSpr->setScale(0.55f);
            auto* nextBtn = CCMenuItemSpriteExtra::create(nextSpr, this, menu_selector(MenuBackgroundsPopup::onNextPage));
            nextBtn->setPosition({ 130.f, pageY });
            navMenu->addChild(nextBtn);
            m_nextPageBtn = nextBtn;

            auto* minusSpr = ButtonSprite::create("-", "bigFont.fnt", "GJ_button_04.png", 0.5f);
            minusSpr->setScale(0.42f);
            auto* minusBtn = CCMenuItemSpriteExtra::create(minusSpr, this, menu_selector(MenuBackgroundsPopup::onStepPerPage));
            minusBtn->setTag(-1);
            minusBtn->setPosition({ size.width - 122.f, pageY });
            navMenu->addChild(minusBtn);

            auto* perPageLbl = CCLabelBMFont::create("12/pg", "bigFont.fnt");
            perPageLbl->setScale(0.34f);
            perPageLbl->setPosition({ size.width - 78.f, pageY });
            m_mainLayer->addChild(perPageLbl, 6);
            m_perPageLabel = perPageLbl;

            auto* plusPgSpr = ButtonSprite::create("+", "bigFont.fnt", "GJ_button_01.png", 0.5f);
            plusPgSpr->setScale(0.42f);
            auto* plusPgBtn = CCMenuItemSpriteExtra::create(plusPgSpr, this, menu_selector(MenuBackgroundsPopup::onStepPerPage));
            plusPgBtn->setTag(1);
            plusPgBtn->setPosition({ size.width - 34.f, pageY });
            navMenu->addChild(plusPgBtn);

            float botY = 24.f;

            auto* newSpr = createSpriteOrTextButton("new.png"_spr, "New", "GJ_button_01.png", 32.f, 0.65f);
            auto* newBtn = CCMenuItemSpriteExtra::create(newSpr, this, menu_selector(MenuBackgroundsPopup::onNewImage));
            newBtn->setPosition({ 40.f, botY });
            navMenu->addChild(newBtn);

            auto* newLbl = CCLabelBMFont::create("Import", "goldFont.fnt");
            newLbl->setScale(0.36f);
            newLbl->setAnchorPoint({ 0.f, 0.5f });
            newLbl->setPosition({ 60.f, botY });
            m_mainLayer->addChild(newLbl, 6);

            auto* applySpr = ButtonSprite::create("Apply", "goldFont.fnt", "GJ_button_02.png", 0.8f);
            applySpr->setScale(0.65f);
            auto* applyBtn = CCMenuItemSpriteExtra::create(applySpr, this, menu_selector(MenuBackgroundsPopup::onApply));
            applyBtn->setPosition({ size.width * 0.5f, botY });
            navMenu->addChild(applyBtn);

            auto* advLbl = CCLabelBMFont::create("Per-Screen", "goldFont.fnt");
            advLbl->setScale(0.36f);
            advLbl->setAnchorPoint({ 1.f, 0.5f });
            advLbl->setPosition({ size.width - 52.f, botY });
            m_mainLayer->addChild(advLbl, 6);

            CCNode* advSpr = nullptr;
            if (auto* customPlus = CCSprite::create("plus.png"_spr)) {
                geode::cocos::limitNodeSize(customPlus, { 28.f, 28.f }, 1.f, 0.05f);
                advSpr = customPlus;
            } else {
                auto* fb = CircleButtonSprite::createWithSpriteFrameName(
                    "GJ_plusBtn_001.png",
                    1.f,
                    CircleBaseColor::Green,
                    CircleBaseSize::Small
                );
                fb->setScale(0.75f);
                advSpr = fb;
            }
            auto* advBtn = CCMenuItemSpriteExtra::create(advSpr, this, menu_selector(MenuBackgroundsPopup::onAdvanced));
            advBtn->setPosition({ size.width - 32.f, botY });
            navMenu->addChild(advBtn);

            updateTabVisuals();
            rebuildList();
            return true;
        }

        void updateTabVisuals() {
            if (m_croppedTabBtn) {
                auto* spr = ButtonSprite::create(
                    "Cropped",
                    "goldFont.fnt",
                    m_showingCropped ? "GJ_button_02.png" : "GJ_button_05.png",
                    0.8f
                );
                spr->setScale(0.56f);
                m_croppedTabBtn->setNormalImage(spr);
            }
            if (m_uncroppedTabBtn) {
                auto* spr = ButtonSprite::create(
                    "Uncropped",
                    "goldFont.fnt",
                    !m_showingCropped ? "GJ_button_02.png" : "GJ_button_05.png",
                    0.8f
                );
                spr->setScale(0.56f);
                m_uncroppedTabBtn->setNormalImage(spr);
            }
            if (m_colMidLabel) {
                m_colMidLabel->setVisible(m_showingCropped);
            }
            if (m_perPageLabel) {
                m_perPageLabel->setString(fmt::format("{}/pg", BackgroundManager::get().itemsPerPage()).c_str());
            }
        }

        void rebuildList() {
            auto* content = m_scroll->m_contentLayer;
            content->removeAllChildrenWithCleanup(true);

            auto& mgr = BackgroundManager::get();
            std::string qLower = toLowerCopy(m_searchQuery);
            int perPage = mgr.itemsPerPage();

            auto scrollSize = m_scroll->getContentSize();
            float rowW = scrollSize.width - 4.f;
            float rowH = 38.f;
            float gap = 3.f;

            if (m_showingCropped) {
                std::vector<CroppedBg const*> items;
                for (auto const& c : mgr.croppedList()) {
                    if (qLower.empty() || toLowerCopy(c.name).find(qLower) != std::string::npos) {
                        items.push_back(&c);
                    }
                }

                int totalPages = std::max(1, static_cast<int>((items.size() + perPage - 1) / perPage));
                m_page = std::clamp(m_page, 0, totalPages - 1);

                size_t startIdx = static_cast<size_t>(m_page) * perPage;
                size_t endIdx = std::min(items.size(), startIdx + perPage);
                size_t shown = endIdx > startIdx ? (endIdx - startIdx) : 0;

                float totalH = gap + static_cast<float>(shown) * (rowH + gap);
                float contentH = std::max(scrollSize.height, totalH);
                content->setContentSize({ scrollSize.width, contentH });

                if (shown == 0) {
                    auto* emptyLbl = CCLabelBMFont::create("No cropped backgrounds yet - tap New or Crop an image", "bigFont.fnt");
                    emptyLbl->setScale(0.30f);
                    emptyLbl->setPosition({ scrollSize.width * 0.5f, contentH * 0.5f });
                    content->addChild(emptyLbl);
                } else {
                    float curY = contentH - gap;
                    for (size_t idx = startIdx; idx < endIdx; ++idx) {
                        auto const* c = items[idx];
                        curY -= rowH;

                        auto* row = CCNode::create();
                        row->ignoreAnchorPointForPosition(false);
                        row->setAnchorPoint({ 0.f, 0.f });
                        row->setContentSize({ rowW, rowH });
                        row->setPosition({ 2.f, curY });

                        auto* card = CCScale9Sprite::create("square02b_001.png");
                        card->setContentSize({ rowW, rowH });
                        card->setColor(((idx - startIdx) % 2 == 0) ? ccColor3B{ 156, 84, 42 } : ccColor3B{ 136, 72, 34 });
                        card->setOpacity(245);
                        card->setPosition({ rowW * 0.5f, rowH * 0.5f });
                        row->addChild(card, 0);

                        auto* thumb = createThumbNode(mgr.croppedThumbPath(*c), mgr.croppedImagePath(*c), { 48.f, 27.f });
                        thumb->setPosition({ 28.f, rowH * 0.5f });
                        row->addChild(thumb, 2);

                        auto* nameLbl = CCLabelBMFont::create(c->name.c_str(), "bigFont.fnt");
                        nameLbl->setAnchorPoint({ 0.f, 0.5f });
                        nameLbl->limitLabelWidth(150.f, 0.36f, 0.14f);
                        nameLbl->setPosition({ 58.f, rowH - 12.f });
                        row->addChild(nameLbl, 2);

                        auto* dimLbl = CCLabelBMFont::create(fmt::format("{}x{}", c->width, c->height).c_str(), "goldFont.fnt");
                        dimLbl->setAnchorPoint({ 0.f, 0.5f });
                        dimLbl->setScale(0.32f);
                        dimLbl->setPosition({ 58.f, 10.f });
                        row->addChild(dimLbl, 2);

                        auto* rMenu = CCMenu::create();
                        rMenu->setPosition({ 0.f, 0.f });
                        row->addChild(rMenu, 3);

                        bool isActive = (mgr.activeCroppedId() == c->id);
                        if (isActive) {
                            auto* inUseSpr = createSpriteOrTextButton("in-use.png"_spr, "In Use", "GJ_button_04.png", 26.f, 0.42f);
                            auto* inUseBtn = CCMenuItemSpriteExtra::create(inUseSpr, this, menu_selector(MenuBackgroundsPopup::onToggleActiveCrop));
                            inUseBtn->setUserObject("crop-id"_spr, CCString::create(c->id));
                            inUseBtn->setPosition({ rowW - 140.f, rowH * 0.5f });
                            rMenu->addChild(inUseBtn);
                        } else {
                            auto* useSpr = createSpriteOrTextButton("use.png"_spr, "Use", "GJ_button_03.png", 26.f, 0.42f);
                            auto* useBtn = CCMenuItemSpriteExtra::create(useSpr, this, menu_selector(MenuBackgroundsPopup::onToggleActiveCrop));
                            useBtn->setUserObject("crop-id"_spr, CCString::create(c->id));
                            useBtn->setPosition({ rowW - 140.f, rowH * 0.5f });
                            rMenu->addChild(useBtn);
                        }

                        auto* renSpr = ButtonSprite::create("Rename", "goldFont.fnt", "GJ_button_05.png", 0.7f);
                        renSpr->setScale(0.42f);
                        auto* renBtn = CCMenuItemSpriteExtra::create(renSpr, this, menu_selector(MenuBackgroundsPopup::onRenameCrop));
                        renBtn->setUserObject("crop-id"_spr, CCString::create(c->id));
                        renBtn->setPosition({ rowW - 94.f, rowH * 0.5f });
                        rMenu->addChild(renBtn);

                        bool hasSource = !c->sourceId.empty() && mgr.findUncropped(c->sourceId) != nullptr;
                        if (hasSource) {
                            auto* recropSpr = createSpriteOrTextButton("refresh.png"_spr, "Recrop", "GJ_button_01.png", 22.f, 0.42f);
                            auto* recropBtn = CCMenuItemSpriteExtra::create(recropSpr, this, menu_selector(MenuBackgroundsPopup::onRecrop));
                            recropBtn->setUserObject("crop-id"_spr, CCString::create(c->id));
                            recropBtn->setPosition({ rowW - 48.f, rowH * 0.5f });
                            rMenu->addChild(recropBtn);
                        }

                        auto* delSpr = CCSprite::createWithSpriteFrameName("GJ_deleteIcon_001.png");
                        delSpr->setScale(0.60f);
                        auto* delBtn = CCMenuItemSpriteExtra::create(delSpr, this, menu_selector(MenuBackgroundsPopup::onDeleteCrop));
                        delBtn->setUserObject("crop-id"_spr, CCString::create(c->id));
                        delBtn->setPosition({ rowW - 18.f, rowH * 0.5f });
                        rMenu->addChild(delBtn);

                        content->addChild(row);
                        curY -= gap;
                    }
                }

                updatePagination(totalPages);
                content->setPosition({ 0.f, scrollSize.height - contentH });
                m_scroll->moveToTop();
            } else {
                std::vector<UncroppedBg const*> items;
                for (auto const& u : mgr.uncroppedList()) {
                    if (qLower.empty() || toLowerCopy(u.name).find(qLower) != std::string::npos) {
                        items.push_back(&u);
                    }
                }

                int totalPages = std::max(1, static_cast<int>((items.size() + perPage - 1) / perPage));
                m_page = std::clamp(m_page, 0, totalPages - 1);

                size_t startIdx = static_cast<size_t>(m_page) * perPage;
                size_t endIdx = std::min(items.size(), startIdx + perPage);
                size_t shown = endIdx > startIdx ? (endIdx - startIdx) : 0;

                float totalH = gap + static_cast<float>(shown) * (rowH + gap);
                float contentH = std::max(scrollSize.height, totalH);
                content->setContentSize({ scrollSize.width, contentH });

                if (shown == 0) {
                    auto* emptyLbl = CCLabelBMFont::create("No uncropped images yet - tap New to import one", "bigFont.fnt");
                    emptyLbl->setScale(0.33f);
                    emptyLbl->setPosition({ scrollSize.width * 0.5f, contentH * 0.5f });
                    content->addChild(emptyLbl);
                } else {
                    float curY = contentH - gap;
                    for (size_t idx = startIdx; idx < endIdx; ++idx) {
                        auto const* u = items[idx];
                        curY -= rowH;

                        auto* row = CCNode::create();
                        row->ignoreAnchorPointForPosition(false);
                        row->setAnchorPoint({ 0.f, 0.f });
                        row->setContentSize({ rowW, rowH });
                        row->setPosition({ 2.f, curY });

                        auto* card = CCScale9Sprite::create("square02b_001.png");
                        card->setContentSize({ rowW, rowH });
                        card->setColor(((idx - startIdx) % 2 == 0) ? ccColor3B{ 156, 84, 42 } : ccColor3B{ 136, 72, 34 });
                        card->setOpacity(245);
                        card->setPosition({ rowW * 0.5f, rowH * 0.5f });
                        row->addChild(card, 0);

                        auto* thumb = createThumbNode(mgr.uncroppedThumbPath(*u), mgr.uncroppedImagePath(*u), { 48.f, 27.f });
                        thumb->setPosition({ 28.f, rowH * 0.5f });
                        row->addChild(thumb, 2);

                        auto* nameLbl = CCLabelBMFont::create(u->name.c_str(), "bigFont.fnt");
                        nameLbl->setAnchorPoint({ 0.f, 0.5f });
                        nameLbl->limitLabelWidth(185.f, 0.36f, 0.14f);
                        nameLbl->setPosition({ 58.f, rowH - 12.f });
                        row->addChild(nameLbl, 2);

                        auto* dimLbl = CCLabelBMFont::create(fmt::format("{}x{}", u->width, u->height).c_str(), "goldFont.fnt");
                        dimLbl->setAnchorPoint({ 0.f, 0.5f });
                        dimLbl->setScale(0.32f);
                        dimLbl->setPosition({ 58.f, 10.f });
                        row->addChild(dimLbl, 2);

                        auto* rMenu = CCMenu::create();
                        rMenu->setPosition({ 0.f, 0.f });
                        row->addChild(rMenu, 3);

                        auto* renSpr = ButtonSprite::create("Rename", "goldFont.fnt", "GJ_button_05.png", 0.7f);
                        renSpr->setScale(0.42f);
                        auto* renBtn = CCMenuItemSpriteExtra::create(renSpr, this, menu_selector(MenuBackgroundsPopup::onRenameUncrop));
                        renBtn->setUserObject("uncrop-id"_spr, CCString::create(u->id));
                        renBtn->setPosition({ rowW - 98.f, rowH * 0.5f });
                        rMenu->addChild(renBtn);

                        auto* cropSpr = ButtonSprite::create("Crop", "goldFont.fnt", "GJ_button_01.png", 0.7f);
                        cropSpr->setScale(0.44f);
                        auto* cropBtn = CCMenuItemSpriteExtra::create(cropSpr, this, menu_selector(MenuBackgroundsPopup::onCropUncrop));
                        cropBtn->setUserObject("uncrop-id"_spr, CCString::create(u->id));
                        cropBtn->setPosition({ rowW - 50.f, rowH * 0.5f });
                        rMenu->addChild(cropBtn);

                        auto* delSpr = CCSprite::createWithSpriteFrameName("GJ_deleteIcon_001.png");
                        delSpr->setScale(0.60f);
                        auto* delBtn = CCMenuItemSpriteExtra::create(delSpr, this, menu_selector(MenuBackgroundsPopup::onDeleteUncrop));
                        delBtn->setUserObject("uncrop-id"_spr, CCString::create(u->id));
                        delBtn->setPosition({ rowW - 18.f, rowH * 0.5f });
                        rMenu->addChild(delBtn);

                        content->addChild(row);
                        curY -= gap;
                    }
                }

                updatePagination(totalPages);
                content->setPosition({ 0.f, scrollSize.height - contentH });
                m_scroll->moveToTop();
            }
        }

        void updatePagination(int totalPages) {
            if (m_pageLabel) {
                m_pageLabel->setString(fmt::format("Page {}/{}", m_page + 1, totalPages).c_str());
            }
            if (m_prevPageBtn) {
                m_prevPageBtn->setEnabled(m_page > 0);
                m_prevPageBtn->setOpacity(m_page > 0 ? 255 : 110);
            }
            if (m_nextPageBtn) {
                m_nextPageBtn->setEnabled(m_page + 1 < totalPages);
                m_nextPageBtn->setOpacity(m_page + 1 < totalPages ? 255 : 110);
            }
        }

        void onTabCropped(CCObject*) {
            m_showingCropped = true;
            m_page = 0;
            updateTabVisuals();
            rebuildList();
        }

        void onTabUncropped(CCObject*) {
            m_showingCropped = false;
            m_page = 0;
            updateTabVisuals();
            rebuildList();
        }

        void onClearSearch(CCObject*) {
            m_searchQuery.clear();
            if (m_searchInput) m_searchInput->setString("", false);
            m_page = 0;
            rebuildList();
        }

        void onPrevPage(CCObject*) {
            if (m_page > 0) {
                --m_page;
                rebuildList();
            }
        }

        void onNextPage(CCObject*) {
            ++m_page;
            rebuildList();
        }

        void onStepPerPage(CCObject* sender) {
            int delta = sender->getTag() * 5;
            int next = std::clamp(BackgroundManager::get().itemsPerPage() + delta, 10, 25);
            BackgroundManager::get().setItemsPerPage(next);
            m_page = 0;
            updateTabVisuals();
            rebuildList();
        }

        void openCropper(std::string const& uncroppedId, std::string const& existingCropId, std::string const& initialName) {
            if (auto* cropper = CropBackgroundPopup::create(
                uncroppedId,
                existingCropId,
                initialName,
                [self = WeakRef(this)](bool saved) {
                    if (!saved) return;
                    if (auto locked = self.lock()) {
                        locked->m_showingCropped = true;
                        locked->updateTabVisuals();
                        locked->rebuildList();
                    }
                }
            )) {
                cropper->show();
            }
        }

        void onNewImage(CCObject*) {
            file::FilePickOptions opts;
            file::FilePickOptions::Filter filter;
            filter.description = "Images";
            filter.files = { "*.png", "*.jpg", "*.jpeg", "*.webp", "*.bmp" };
            opts.filters.push_back(filter);

            async::spawn(
                file::pick(file::PickMode::OpenFile, opts),
                [self = WeakRef(this)](Result<std::optional<asp::fs::Path>> res) {
                    auto locked = self.lock();
                    if (!locked) return;
                    if (!res) {
                        Notification::create("Failed to open file picker", NotificationIcon::Error)->show();
                        return;
                    }
                    auto maybePath = res.unwrap();
                    if (!maybePath) return;

                    auto importRes = BackgroundManager::get().importUncroppedFile(*maybePath);
                    if (!importRes.ok) {
                        Notification::create(importRes.message, NotificationIcon::Error)->show();
                        return;
                    }

                    Notification::create(importRes.message, NotificationIcon::Success)->show();

                    if (importRes.wasCroppedDuplicate) {
                        locked->m_showingCropped = true;
                        locked->updateTabVisuals();
                        locked->rebuildList();
                    } else {
                        locked->m_showingCropped = false;
                        locked->updateTabVisuals();
                        locked->rebuildList();
                        if (auto const* u = BackgroundManager::get().findUncropped(importRes.existingId)) {
                            locked->openCropper(u->id, "", u->name);
                        }
                    }
                }
            );
        }

        void onToggleActiveCrop(CCObject* sender) {
            auto* node = typeinfo_cast<CCNode*>(sender);
            if (!node) return;
            auto* idStr = typeinfo_cast<CCString*>(node->getUserObject("crop-id"_spr));
            if (!idStr) return;

            std::string clickedId = idStr->getCString();
            auto& mgr = BackgroundManager::get();
            if (mgr.activeCroppedId() == clickedId) {
                mgr.setActiveCroppedId("");
            } else {
                mgr.setActiveCroppedId(clickedId);
            }
            mgr.refreshOpenScenes();
            rebuildList();
        }

        void onRenameCrop(CCObject* sender) {
            auto* node = typeinfo_cast<CCNode*>(sender);
            if (!node) return;
            auto* idStr = typeinfo_cast<CCString*>(node->getUserObject("crop-id"_spr));
            if (!idStr) return;
            std::string cropId = idStr->getCString();
            auto const* c = BackgroundManager::get().findCropped(cropId);
            if (!c) return;

            if (auto* ren = RenameBgPopup::create(c->name, [self = WeakRef(this), cropId](std::string const& newName) {
                BackgroundManager::get().renameCropped(cropId, newName);
                if (auto locked = self.lock()) locked->rebuildList();
            })) {
                ren->show();
            }
        }

        void onRecrop(CCObject* sender) {
            auto* node = typeinfo_cast<CCNode*>(sender);
            if (!node) return;
            auto* idStr = typeinfo_cast<CCString*>(node->getUserObject("crop-id"_spr));
            if (!idStr) return;
            auto const* c = BackgroundManager::get().findCropped(idStr->getCString());
            if (!c || c->sourceId.empty()) return;
            openCropper(c->sourceId, c->id, c->name);
        }

        void onDeleteCrop(CCObject* sender) {
            auto* node = typeinfo_cast<CCNode*>(sender);
            if (!node) return;
            auto* idStr = typeinfo_cast<CCString*>(node->getUserObject("crop-id"_spr));
            if (!idStr) return;
            std::string cropId = idStr->getCString();

            geode::createQuickPopup(
                "Delete Cropped",
                "Delete this cropped background?",
                "Cancel", "Delete",
                [self = WeakRef(this), cropId](auto*, bool yes) {
                    if (!yes) return;
                    BackgroundManager::get().deleteCropped(cropId);
                    BackgroundManager::get().refreshOpenScenes();
                    if (auto locked = self.lock()) locked->rebuildList();
                }
            );
        }

        void onRenameUncrop(CCObject* sender) {
            auto* node = typeinfo_cast<CCNode*>(sender);
            if (!node) return;
            auto* idStr = typeinfo_cast<CCString*>(node->getUserObject("uncrop-id"_spr));
            if (!idStr) return;
            std::string uncropId = idStr->getCString();
            auto const* u = BackgroundManager::get().findUncropped(uncropId);
            if (!u) return;

            if (auto* ren = RenameBgPopup::create(u->name, [self = WeakRef(this), uncropId](std::string const& newName) {
                BackgroundManager::get().renameUncropped(uncropId, newName);
                if (auto locked = self.lock()) locked->rebuildList();
            })) {
                ren->show();
            }
        }

        void onCropUncrop(CCObject* sender) {
            auto* node = typeinfo_cast<CCNode*>(sender);
            if (!node) return;
            auto* idStr = typeinfo_cast<CCString*>(node->getUserObject("uncrop-id"_spr));
            if (!idStr) return;
            auto const* u = BackgroundManager::get().findUncropped(idStr->getCString());
            if (!u) return;
            openCropper(u->id, "", u->name);
        }

        void onDeleteUncrop(CCObject* sender) {
            auto* node = typeinfo_cast<CCNode*>(sender);
            if (!node) return;
            auto* idStr = typeinfo_cast<CCString*>(node->getUserObject("uncrop-id"_spr));
            if (!idStr) return;
            std::string uncropId = idStr->getCString();

            geode::createQuickPopup(
                "Delete Uncropped",
                "Delete this original uncropped image? Existing cropped copies stay intact.",
                "Cancel", "Delete",
                [self = WeakRef(this), uncropId](auto*, bool yes) {
                    if (!yes) return;
                    BackgroundManager::get().deleteUncropped(uncropId);
                    if (auto locked = self.lock()) locked->rebuildList();
                }
            );
        }

        void onApply(CCObject*) {
            BackgroundManager::get().saveConfig();
            BackgroundManager::get().refreshOpenScenes();
            Notification::create("Background settings applied!", NotificationIcon::Success)->show();
        }

        void onAdvanced(CCObject*) {
            if (auto* adv = AdvancedBgSpotsPopup::create()) {
                adv->show();
            }
        }

    public:
        static MenuBackgroundsPopup* create() {
            auto* ret = new MenuBackgroundsPopup();
            if (ret && ret->init()) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }
    };
}

class $modify(AVSBgWorkshopGarageLayer, GJGarageLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("GJGarageLayer::init", "geode.node-ids");
    }

    void onOpenBgWorkshop(CCObject*) {
        if (auto* popup = MenuBackgroundsPopup::create()) {
            popup->show();
        }
    }

    bool init() {
        if (!GJGarageLayer::init()) return false;

        auto* icon = createGarageWorkshopIcon();
        if (!icon) return true;

        auto winSize = CCDirector::get()->getWinSize();
        auto* menu = CCMenu::create();
        menu->setID("avs-bg-workshop-menu"_spr);
        menu->setPosition({ 0.f, 0.f });
        this->addChild(menu, 20);

        auto* btn = CCMenuItemSpriteExtra::create(
            icon,
            this,
            menu_selector(AVSBgWorkshopGarageLayer::onOpenBgWorkshop)
        );
        btn->setID("avs-bg-workshop-btn"_spr);
        btn->setPosition({ winSize.width - 28.f, winSize.height * 0.5f });
        menu->addChild(btn);

        return true;
    }
};
