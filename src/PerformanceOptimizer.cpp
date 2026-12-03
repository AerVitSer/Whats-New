#include <Geode/Geode.hpp>
#include <Geode/modify/CCGLProgram.hpp>
#include <Geode/modify/ShaderLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/CCParticleSystem.hpp>
#include <Geode/modify/CCParticleSystemQuad.hpp>
#include <Geode/modify/CCLabelBMFont.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using namespace geode::prelude;

namespace {
    std::atomic<bool> g_optimizeShaders{ true };
    std::atomic<bool> g_shaderDownscale{ true };
    std::atomic<bool> g_optimizeObjects{ true };
    std::atomic<bool> g_optimizeTriggers{ true };
    std::atomic<bool> g_reduceGlow{ false };
    std::atomic<bool> g_forceLdm{ false };
    std::atomic<bool> g_perfMonitor{ false };

    struct PerfStats {
        double frameTrigMs = 0.0;
        double frameVisMs = 0.0;
        double frameShadMs = 0.0;
        double framePartMs = 0.0;

        double emaFrameMs = 16.6;
        double emaTrigMs = 0.0;
        double emaVisMs = 0.0;
        double emaShadMs = 0.0;
        double emaPartMs = 0.0;
        double lastCheckpointMs = 0.0;
        double lastFrameEpoch = 0.0;

        static PerfStats& get() {
            static PerfStats instance;
            return instance;
        }

        void clearAll() {
            frameTrigMs = 0.0;
            frameVisMs = 0.0;
            frameShadMs = 0.0;
            framePartMs = 0.0;
            emaFrameMs = 16.6;
            emaTrigMs = 0.0;
            emaVisMs = 0.0;
            emaShadMs = 0.0;
            emaPartMs = 0.0;
            lastCheckpointMs = 0.0;
            lastFrameEpoch = 0.0;
        }

        void resetFrameAccumulators(double nowSec) {
            if (lastFrameEpoch > 0.0) {
                double dtMs = (nowSec - lastFrameEpoch) * 1000.0;
                if (dtMs > 0.5 && dtMs < 5000.0) {
                    emaFrameMs = emaFrameMs * 0.85 + dtMs * 0.15;
                }
            }
            lastFrameEpoch = nowSec;
            emaTrigMs = emaTrigMs * 0.85 + frameTrigMs * 0.15;
            emaVisMs = emaVisMs * 0.85 + frameVisMs * 0.15;
            emaShadMs = emaShadMs * 0.85 + frameShadMs * 0.15;
            emaPartMs = emaPartMs * 0.85 + framePartMs * 0.15;
            frameTrigMs = 0.0;
            frameVisMs = 0.0;
            frameShadMs = 0.0;
            framePartMs = 0.0;
        }
    };

    double nowSeconds() {
        using namespace std::chrono;
        return duration<double>(steady_clock::now().time_since_epoch()).count();
    }

    class PerfMonitorHUD : public CCNode {
    public:
        Ref<CCLayerColor> m_bg;
        Ref<CCLabelBMFont> m_label;
        double m_lastUpdateSec = 0.0;

        static PerfMonitorHUD* create() {
            auto* ret = new PerfMonitorHUD();
            if (ret && ret->init()) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }

        bool init() override {
            if (!CCNode::init()) return false;
            this->setAnchorPoint({ 0.f, 1.f });
            this->setContentSize({ 220.f, 38.f });

            auto* bg = CCLayerColor::create({ 0, 0, 0, 150 }, 220.f, 38.f);
            bg->setTouchEnabled(false);
            bg->ignoreAnchorPointForPosition(false);
            bg->setAnchorPoint({ 0.f, 1.f });
            bg->setPosition({ 0.f, 38.f });
            this->addChild(bg, 0);
            m_bg = bg;

            auto* lbl = CCLabelBMFont::create("Perf Monitor...", "chatFont.fnt");
            lbl->setAnchorPoint({ 0.f, 1.f });
            lbl->setScale(0.56f);
            lbl->setPosition({ 5.f, 35.f });
            lbl->setColor({ 220, 255, 220 });
            this->addChild(lbl, 1);
            m_label = lbl;

            return true;
        }

        void tickAndRefresh(double nowSec) {
            bool enabled = g_perfMonitor.load();
            this->setVisible(enabled);
            if (!enabled) return;

            if (nowSec - m_lastUpdateSec < 0.25) return;
            m_lastUpdateSec = nowSec;

            auto& s = PerfStats::get();
            double fps = s.emaFrameMs > 0.1 ? (1000.0 / s.emaFrameMs) : 0.0;
            auto text = fmt::format(
                "FPS:{:.0f} ({:.1f}ms)  Chk:{:.1f}ms\nTrig:{:.2f} Vis:{:.2f} Shad:{:.2f} Part:{:.2f}",
                fps, s.emaFrameMs, s.lastCheckpointMs,
                s.emaTrigMs, s.emaVisMs, s.emaShadMs, s.emaPartMs
            );
            if (m_label) {
                m_label->setString(text.c_str());
                auto sz = m_label->getScaledContentSize();
                float w = std::max(180.f, sz.width + 10.f);
                float h = std::max(26.f, sz.height + 6.f);
                this->setContentSize({ w, h });
                if (m_bg) {
                    m_bg->setContentSize({ w, h });
                    m_bg->setPosition({ 0.f, h });
                }
                m_label->setPosition({ 5.f, h - 3.f });
            }
        }
    };

    void replaceAll(std::string& str, std::string const& from, std::string const& to) {
        if (from.empty()) return;
        size_t pos = 0;
        while ((pos = str.find(from, pos)) != std::string::npos) {
            str.replace(pos, from.size(), to);
            pos += to.size();
        }
    }

    std::string optimizeGDShaderFragment(std::string src) {
        bool looksPostProcess = src.size() > 600
            && src.find("texture2D") != std::string::npos
            && (src.find("v_texCoord") != std::string::npos || src.find("_textureScale") != std::string::npos);

        if (!looksPostProcess || src.find("#version") != std::string::npos) {
            return src;
        }

        if (src.find("precision highp float;") != std::string::npos) {
            replaceAll(
                src,
                "precision highp float;",
                "#ifdef GL_ES\nprecision mediump float;\n#endif"
            );
        } else if (src.find("precision mediump float;") == std::string::npos) {
            src = "#ifdef GL_ES\nprecision mediump float;\n#endif\n" + src;
        }

        replaceAll(src, "highp float", "mediump float");
        replaceAll(src, "highp vec3", "mediump vec3");
        replaceAll(src, "highp vec4", "mediump vec4");
        replaceAll(src, "varying vec2 v_texCoord;", "varying highp vec2 v_texCoord;");

        return src;
    }

    template <typename Obj>
    bool isObjHighDetail(Obj* obj) {
        if constexpr (requires { obj->m_isHighDetail; }) {
            return obj->m_isHighDetail;
        } else {
            return false;
        }
    }

    template <typename Obj>
    bool isObjGroupParent(Obj* obj) {
        if constexpr (requires { obj->m_isGroupParent; }) {
            return obj->m_isGroupParent;
        } else {
            return false;
        }
    }

    template <typename Obj>
    void disableObjGlow(Obj* obj) {
        if constexpr (requires { obj->m_hasNoGlow; }) {
            obj->m_hasNoGlow = true;
        }
        if constexpr (requires { obj->m_glowSprite; }) {
            if (obj->m_glowSprite) {
                obj->m_glowSprite->setVisible(false);
            }
        }
    }

    template <typename Inst>
    bool hasEmptyAnimMap(Inst const& inst) {
        if constexpr (requires { inst.m_enterEffectAnimMap; }) {
            return inst.m_enterEffectAnimMap.empty();
        } else {
            return false;
        }
    }

    template <typename Inst>
    int getInstTargetID(Inst const& inst) {
        if constexpr (requires { inst.m_targetID; }) {
            return inst.m_targetID;
        } else {
            return 0;
        }
    }
}

class $modify(AVSOptimizedGLProgram, CCGLProgram) {
    bool initWithVertexShaderByteArray(const GLchar* vShaderByteArray, const GLchar* fShaderByteArray) {
#if defined(GEODE_IS_ANDROID) || defined(GEODE_IS_IOS)
        if (!g_optimizeShaders.load() || !fShaderByteArray) {
            return CCGLProgram::initWithVertexShaderByteArray(vShaderByteArray, fShaderByteArray);
        }

        std::string frag(fShaderByteArray);
        std::string optimized = optimizeGDShaderFragment(frag);
        return CCGLProgram::initWithVertexShaderByteArray(vShaderByteArray, optimized.c_str());
#else
        return CCGLProgram::initWithVertexShaderByteArray(vShaderByteArray, fShaderByteArray);
#endif
    }
};

class $modify(AVSOptimizedShaderLayer, ShaderLayer) {
    void setupShader(bool p0) {
        ShaderLayer::setupShader(p0);

        if (!g_shaderDownscale.load() || !m_renderTexture || !m_sprite) return;

        constexpr float kScale = 0.75f;
        int origW = static_cast<int>(m_targetTextureSize.width);
        int origH = static_cast<int>(m_targetTextureSize.height);
        if (origW < 128 || origH < 128) return;

        int newW = std::max(64, static_cast<int>(std::lround(m_targetTextureSize.width * kScale)));
        int newH = std::max(64, static_cast<int>(std::lround(m_targetTextureSize.height * kScale)));

        auto* director = CCDirector::sharedDirector();
        float prevScale = director->getContentScaleFactor();
        CCSize origContentSize = m_sprite->getContentSize();
        float origSprScaleX = m_sprite->getScaleX();
        float origSprScaleY = m_sprite->getScaleY();

        director->setContentScaleFactor(1.0f);
        auto* newRT = CCRenderTexture::create(newW, newH, kCCTexture2DPixelFormat_RGBA8888);
        director->setContentScaleFactor(prevScale);

        if (!newRT || !newRT->getSprite() || !newRT->getSprite()->getTexture()) return;

        newRT->retain();
        m_renderTexture->release();
        m_renderTexture = newRT;

        m_screenSize.width = static_cast<float>(newW);
        m_screenSize.height = static_cast<float>(newH);
        m_targetTextureSize = m_screenSize;
        m_scaleFactor *= kScale;

        auto* tex = m_renderTexture->getSprite()->getTexture();
        tex->setAntiAliasTexParameters();
        m_antiAlias = true;
        m_configuredAntiAlias = true;

        m_sprite->setTexture(tex);
        m_textureContentSize = tex->getContentSize();

        director->setContentScaleFactor(m_scaleFactor);
        m_sprite->setTextureRect({ -1.f, -1.f, m_screenSize.width + 2.f, m_screenSize.height + 2.f });
        director->setContentScaleFactor(prevScale);

        CCSize newContentSize = m_sprite->getContentSize();
        if (newContentSize.width > 1.f && std::abs(newContentSize.width - origContentSize.width) > 1.f) {
            m_sprite->setScaleX(origSprScaleX * (origContentSize.width / newContentSize.width));
            m_sprite->setScaleY(origSprScaleY * (origContentSize.height / newContentSize.height));
        }
    }

    void visit() {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        ShaderLayer::visit();

        if (measure) {
            PerfStats::get().frameShadMs += (nowSeconds() - t0) * 1000.0;
        }
    }
};

class $modify(AVSOptimizedBGL, GJBaseGameLayer) {
    struct Fields {
        bool m_inNonFinalSubstep = false;
        bool m_timingTrig = false;
        bool m_isPlayLayer = false;
        bool m_checkedPlayLayer = false;
        std::array<int8_t, 10000> m_pureDecoGroupCache;
        std::vector<GameObject*> m_deferredSectionObjects;
    };

    bool checkIsPlayLayer() {
        if (!m_fields->m_checkedPlayLayer) {
            m_fields->m_checkedPlayLayer = true;
            m_fields->m_isPlayLayer = (PlayLayer::get() != nullptr);
            m_fields->m_pureDecoGroupCache.fill(-1);
            m_fields->m_deferredSectionObjects.reserve(512);
        }
        return m_fields->m_isPlayLayer;
    }

    bool isGroupPureDeco(int groupID) {
        if (groupID <= 0 || groupID >= static_cast<int>(m_fields->m_pureDecoGroupCache.size())) return false;

        int8_t cached = m_fields->m_pureDecoGroupCache[groupID];
        if (cached >= 0) {
            return cached == 1;
        }

        auto* arr = this->getGroup(groupID);
        bool pure = false;
        if (arr && arr->count() > 0) {
            pure = true;
            for (auto* obj : CCArrayExt<GameObject*>(arr)) {
                if (!obj || static_cast<int>(obj->m_objectType) != 7 || isObjGroupParent(obj)) {
                    pure = false;
                    break;
                }
            }
        }

        m_fields->m_pureDecoGroupCache[groupID] = pure ? 1 : 0;
        return pure;
    }

    void flushDeferredSections() {
        auto& vec = m_fields->m_deferredSectionObjects;
        if (vec.empty()) return;

        bool prev = m_fields->m_inNonFinalSubstep;
        m_fields->m_inNonFinalSubstep = false;

        std::sort(vec.begin(), vec.end());
        vec.erase(std::unique(vec.begin(), vec.end()), vec.end());
        for (auto* obj : vec) {
            if (obj) {
                GJBaseGameLayer::updateObjectSection(obj);
            }
        }
        vec.clear();
        m_fields->m_inNonFinalSubstep = prev;
    }

    void resetLevelVariables() {
        m_fields->m_deferredSectionObjects.clear();
        m_fields->m_pureDecoGroupCache.fill(-1);
        m_fields->m_inNonFinalSubstep = false;
        m_fields->m_checkedPlayLayer = false;
        GJBaseGameLayer::resetLevelVariables();
    }

    void updateObjectSection(GameObject* obj) {
        if (g_optimizeTriggers.load() && m_fields->m_inNonFinalSubstep && checkIsPlayLayer()) {
            if (obj && static_cast<int>(obj->m_objectType) == 7) {
                auto& vec = m_fields->m_deferredSectionObjects;
                if (vec.empty() || vec.back() != obj) {
                    vec.push_back(obj);
                }
                return;
            }
        }
        GJBaseGameLayer::updateObjectSection(obj);
    }

    void processAreaActions(float dt, bool isLastStep) {
        bool measure = g_perfMonitor.load() && !m_fields->m_timingTrig;
        double t0 = measure ? nowSeconds() : 0.0;

        bool optTrig = g_optimizeTriggers.load() && !isLastStep && checkIsPlayLayer();
        std::vector<bool*> pausedPtrs;

        if (optTrig) {
            auto collectPureDeco = [&](auto& vec) {
                for (auto& inst : vec) {
                    if (inst.m_paused) continue;
                    if (!hasEmptyAnimMap(inst)) continue;
                    int gid = getInstTargetID(inst);
                    if (isGroupPureDeco(gid)) {
                        inst.m_paused = true;
                        pausedPtrs.push_back(&inst.m_paused);
                    }
                }
            };

            if constexpr (requires { m_gameState.m_moveEffectInstances; }) {
                collectPureDeco(m_gameState.m_moveEffectInstances);
            }
            if constexpr (requires { m_gameState.m_rotateEffectInstances; }) {
                collectPureDeco(m_gameState.m_rotateEffectInstances);
            }
            if constexpr (requires { m_gameState.m_scaleEffectInstances; }) {
                collectPureDeco(m_gameState.m_scaleEffectInstances);
            }
        }

        bool prevSubstep = m_fields->m_inNonFinalSubstep;
        m_fields->m_inNonFinalSubstep = !isLastStep;
        GJBaseGameLayer::processAreaActions(dt, isLastStep);
        m_fields->m_inNonFinalSubstep = prevSubstep;

        for (bool* ptr : pausedPtrs) {
            *ptr = false;
        }

        if (isLastStep) {
            flushDeferredSections();
        }

        if (measure) {
            PerfStats::get().frameTrigMs += (nowSeconds() - t0) * 1000.0;
        }
    }

    void processMoveActionsStep(float dt, bool isLastStep) {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        bool prevTiming = m_fields->m_timingTrig;
        bool prevSubstep = m_fields->m_inNonFinalSubstep;
        m_fields->m_timingTrig = true;
        m_fields->m_inNonFinalSubstep = !isLastStep;

        GJBaseGameLayer::processMoveActionsStep(dt, isLastStep);

        m_fields->m_inNonFinalSubstep = prevSubstep;
        m_fields->m_timingTrig = prevTiming;

        if (isLastStep) {
            flushDeferredSections();
        }

        if (measure) {
            PerfStats::get().frameTrigMs += (nowSeconds() - t0) * 1000.0;
        }
    }
};

class $modify(AVSOptimizedPlayLayer, PlayLayer) {
    struct Fields {
        FMOD::Sound* m_prewarmedCheckpoint = nullptr;
        Ref<PerfMonitorHUD> m_perfHud;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        PerfStats::get().clearAll();

        if (!PlayLayer::init(level, dontCreateObjects)) return false;

        auto winSize = CCDirector::get()->getWinSize();
        auto* hud = PerfMonitorHUD::create();
        hud->setID("avs-perf-monitor-hud"_spr);
        hud->setPosition({ 6.f, winSize.height - 6.f });
        hud->setVisible(g_perfMonitor.load());
        this->addChild(hud, 250);
        m_fields->m_perfHud = hud;

        return true;
    }

    void resetLevel() {
        PerfStats::get().clearAll();
        PlayLayer::resetLevel();
    }

    void addObject(GameObject* obj) {
        PlayLayer::addObject(obj);

        if (!obj || static_cast<int>(obj->m_objectType) != 7) return;

        if (g_reduceGlow.load()) {
            disableObjGlow(obj);
        }
        if (g_forceLdm.load() && isObjHighDetail(obj)) {
            obj->m_isHide = true;
            obj->setVisible(false);
        }
    }

    void setupHasCompleted() {
        PlayLayer::setupHasCompleted();

        if (g_optimizeObjects.load() && !m_fields->m_prewarmedCheckpoint) {
            if (auto* engine = FMODAudioEngine::sharedEngine()) {
                if (auto* sys = engine->m_system) {
                    auto full = CCFileUtils::sharedFileUtils()->fullPathForFilename("checkpoint01.ogg", false);
                    if (!full.empty()) {
                        FMOD::Sound* tmp = nullptr;
                        if (sys->createSound(full.c_str(), FMOD_DEFAULT | FMOD_CREATESAMPLE, nullptr, &tmp) == FMOD_OK && tmp) {
                            m_fields->m_prewarmedCheckpoint = tmp;
                        }
                    }
                }
            }
        }
    }

    void updateVisibility(float dt) {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        PlayLayer::updateVisibility(dt);

        if (measure) {
            PerfStats::get().frameVisMs += (nowSeconds() - t0) * 1000.0;
        }
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);

        if (g_perfMonitor.load() || (m_fields->m_perfHud && m_fields->m_perfHud->isVisible())) {
            double now = nowSeconds();
            PerfStats::get().resetFrameAccumulators(now);
            if (m_fields->m_perfHud) {
                m_fields->m_perfHud->tickAndRefresh(now);
            }
        }
    }

    void storeCheckpoint(CheckpointObject* cp) {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        PlayLayer::storeCheckpoint(cp);

        if (measure) {
            PerfStats::get().lastCheckpointMs = (nowSeconds() - t0) * 1000.0;
        }
    }

    void onExit() {
        if (m_fields->m_prewarmedCheckpoint) {
            m_fields->m_prewarmedCheckpoint->release();
            m_fields->m_prewarmedCheckpoint = nullptr;
        }
        PlayLayer::onExit();
    }
};

class $modify(AVSOptimizedLabelBMFont, CCLabelBMFont) {
    void setString(char const* newString, bool needUpdateLabel) {
        if (g_optimizeObjects.load() && newString) {
            if (auto* pl = PlayLayer::get()) {
                auto* parent = this->getParent();
                if ((parent == pl || parent == pl->m_uiLayer) && this->getChildrenCount() > 0) {
                    if (auto* cur = this->getString()) {
                        if (std::strcmp(cur, newString) == 0) {
                            return;
                        }
                    }
                }
            }
        }
        CCLabelBMFont::setString(newString, needUpdateLabel);
    }
};

class $modify(AVSOptimizedParticleSystem, CCParticleSystem) {
    void update(float dt) {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        if (g_optimizeTriggers.load() && PlayLayer::get()) {
            if (!this->isActive() && this->getParticleCount() == 0) {
                if (measure) PerfStats::get().framePartMs += (nowSeconds() - t0) * 1000.0;
                return;
            }
        }

        CCParticleSystem::update(dt);

        if (measure) {
            PerfStats::get().framePartMs += (nowSeconds() - t0) * 1000.0;
        }
    }
};

class $modify(AVSOptimizedParticleQuad, CCParticleSystemQuad) {
    void draw() {
        if (g_optimizeObjects.load()) {
            if (!this->isVisible() || this->getParticleCount() == 0 || this->getOpacity() <= 2) return;
        }
        CCParticleSystemQuad::draw();
    }
};

$on_mod(Loaded) {
    auto* mod = Mod::get();
    g_optimizeShaders.store(mod->getSettingValue<bool>("optimize-shaders"));
    g_shaderDownscale.store(mod->getSettingValue<bool>("shader-downscale"));
    g_optimizeObjects.store(mod->getSettingValue<bool>("optimize-objects"));
    g_optimizeTriggers.store(mod->getSettingValue<bool>("optimize-triggers"));
    g_reduceGlow.store(mod->getSettingValue<bool>("reduce-object-glow"));
    g_forceLdm.store(mod->getSettingValue<bool>("force-ldm-objects"));
    g_perfMonitor.store(mod->getSettingValue<bool>("perf-monitor"));

    geode::listenForSettingChanges<bool>("optimize-shaders", [](bool val) {
        g_optimizeShaders.store(val);
    });
    geode::listenForSettingChanges<bool>("shader-downscale", [](bool val) {
        g_shaderDownscale.store(val);
    });
    geode::listenForSettingChanges<bool>("optimize-objects", [](bool val) {
        g_optimizeObjects.store(val);
    });
    geode::listenForSettingChanges<bool>("optimize-triggers", [](bool val) {
        g_optimizeTriggers.store(val);
    });
    geode::listenForSettingChanges<bool>("reduce-object-glow", [](bool val) {
        g_reduceGlow.store(val);
    });
    geode::listenForSettingChanges<bool>("force-ldm-objects", [](bool val) {
        g_forceLdm.store(val);
    });
    geode::listenForSettingChanges<bool>("perf-monitor", [](bool val) {
        g_perfMonitor.store(val);
    });
}
