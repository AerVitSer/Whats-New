#include <Geode/Geode.hpp>
#include <Geode/modify/CCGLProgram.hpp>
#include <Geode/modify/ShaderLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/GameObject.hpp>
#include <Geode/modify/CCParticleSystemQuad.hpp>
#include <Geode/modify/CCLabelBMFont.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>

using namespace geode::prelude;

namespace {
    std::atomic<bool> g_optimizeShaders{ true };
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

        void resetFrameAccumulators(double nowSec) {
            if (lastFrameEpoch > 0.0) {
                double dtMs = (nowSec - lastFrameEpoch) * 1000.0;
                if (dtMs > 0.5 && dtMs < 500.0) {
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

        if (!looksPostProcess) {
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

    bool isNearZero(float v) {
        return std::abs(v) < 0.0004f;
    }

    template <typename State>
    bool hasAnyVisibleShaderEffect(State const& s) {
        if constexpr (requires { s.m_radialBlurSize; }) {
            if (!isNearZero(s.m_radialBlurSize)) return true;
        }
        if constexpr (requires { s.m_blurIntensity; }) {
            if (!isNearZero(s.m_blurIntensity)) return true;
        }
        if constexpr (requires { s.m_motionBlurTargetX; s.m_motionBlurTargetY; }) {
            if (!isNearZero(s.m_motionBlurTargetX) || !isNearZero(s.m_motionBlurTargetY)) return true;
        }
        if constexpr (requires { s.m_bulgeValue; }) {
            if (!isNearZero(s.m_bulgeValue)) return true;
        }
        if constexpr (requires { s.m_pinchTargetX; s.m_pinchTargetY; }) {
            if (!isNearZero(s.m_pinchTargetX) || !isNearZero(s.m_pinchTargetY)) return true;
        }
        if constexpr (requires { s.m_chromaticTargetX; s.m_chromaticTargetY; }) {
            if (!isNearZero(s.m_chromaticTargetX) || !isNearZero(s.m_chromaticTargetY)) return true;
        }
        if constexpr (requires { s.m_grayscaleValue; }) {
            if (!isNearZero(s.m_grayscaleValue)) return true;
        }
        if constexpr (requires { s.m_invertColorEditRGB; }) {
            if (!isNearZero(s.m_invertColorEditRGB)) return true;
        }
        if constexpr (requires { s.m_hueShiftDegrees; }) {
            if (!isNearZero(s.m_hueShiftDegrees)) return true;
        }
        if constexpr (requires { s.m_splitTargetRows; s.m_splitTargetCols; }) {
            if (!isNearZero(s.m_splitTargetRows) || !isNearZero(s.m_splitTargetCols)) return true;
        }
        if constexpr (requires { s.m_pixelateTargetX; s.m_pixelateTargetY; }) {
            if (!isNearZero(s.m_pixelateTargetX) || !isNearZero(s.m_pixelateTargetY)) return true;
        }
        if constexpr (requires { s.m_lensCircleSize; }) {
            if (!isNearZero(s.m_lensCircleSize - 1.f) && !isNearZero(s.m_lensCircleSize)) return true;
        }
        if constexpr (requires { s.m_glitchStrength; }) {
            if (!isNearZero(s.m_glitchStrength)) return true;
        }
        if constexpr (requires { s.m_cGEnable; }) {
            if (s.m_cGEnable) return true;
        }
        if constexpr (requires { s.m_cGStrength; }) {
            if (!isNearZero(s.m_cGStrength)) return true;
        }
        if constexpr (requires { s.m_sepiaValue; }) {
            if (!isNearZero(s.m_sepiaValue)) return true;
        }
        if constexpr (requires { s.m_shockWaveStrength; }) {
            if (!isNearZero(s.m_shockWaveStrength)) return true;
        }
        if constexpr (requires { s.m_shockWaveTime; }) {
            if (s.m_shockWaveTime > 0.f) return true;
        }
        if constexpr (requires { s.m_colorChangeCR; s.m_colorChangeCG; s.m_colorChangeCB; s.m_colorChangeBR; s.m_colorChangeBG; s.m_colorChangeBB; }) {
            if (!isNearZero(s.m_colorChangeCR - 1.f) || !isNearZero(s.m_colorChangeCG - 1.f) || !isNearZero(s.m_colorChangeCB - 1.f) ||
                !isNearZero(s.m_colorChangeBR) || !isNearZero(s.m_colorChangeBG) || !isNearZero(s.m_colorChangeBB)) {
                return true;
            }
        }
        return false;
    }

    template <typename Obj>
    void setObjGlowVisible(Obj* obj, bool visible) {
        if constexpr (requires { obj->m_glowSprite; }) {
            if (obj->m_glowSprite) {
                obj->m_glowSprite->setVisible(visible);
            }
        }
    }

    template <typename Obj>
    bool isObjHighDetail(Obj* obj) {
        if constexpr (requires { obj->m_isHighDetail; }) {
            return obj->m_isHighDetail;
        } else {
            return false;
        }
    }

    template <typename State>
    float getCameraAngleDeg(State const& st) {
        if constexpr (requires { st.m_cameraAngle; }) {
            return static_cast<float>(st.m_cameraAngle);
        } else {
            return 0.f;
        }
    }
}

class $modify(AVSOptimizedGLProgram, CCGLProgram) {
    bool initWithVertexShaderByteArray(const GLchar* vShaderByteArray, const GLchar* fShaderByteArray) {
        if (!g_optimizeShaders.load() || !fShaderByteArray) {
            return CCGLProgram::initWithVertexShaderByteArray(vShaderByteArray, fShaderByteArray);
        }

        std::string frag(fShaderByteArray);
        std::string optimized = optimizeGDShaderFragment(frag);
        return CCGLProgram::initWithVertexShaderByteArray(vShaderByteArray, optimized.c_str());
    }
};

class $modify(AVSOptimizedShaderLayer, ShaderLayer) {
    void performCalculations() {
        ShaderLayer::performCalculations();
        if (!g_optimizeShaders.load()) return;

        if (!m_state.m_usesShaders) return;

        bool anyVisibleEffect = hasAnyVisibleShaderEffect(m_state);
        if (!anyVisibleEffect && this->getActionManager() && this->getActionManager()->numberOfRunningActionsInTarget(this) > 0) {
            anyVisibleEffect = true;
        }

        if (!anyVisibleEffect) {
            m_state.m_usesShaders = false;
        }
    }

    void visit() {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        if (g_optimizeShaders.load() && this->isVisible() && !m_state.m_usesShaders) {
            bool hadSpriteVis = m_sprite ? m_sprite->isVisible() : false;
            if (m_sprite) m_sprite->setVisible(false);
            CCNode::visit();
            if (m_sprite) m_sprite->setVisible(hadSpriteVis);
        } else {
            ShaderLayer::visit();
        }

        if (measure) {
            PerfStats::get().frameShadMs += (nowSeconds() - t0) * 1000.0;
        }
    }
};

class $modify(AVSOptimizedGameObject, GameObject) {
    struct Fields {
        bool m_hasCachedOpacity = false;
        GLubyte m_cachedOpacity = 255;
    };

    void updateOrientedBox() {
        if (g_optimizeTriggers.load() && static_cast<int>(m_objectType) == 7) {
            return;
        }
        GameObject::updateOrientedBox();
    }

    void setOpacity(unsigned char opacity) {
        if (g_optimizeTriggers.load() && static_cast<int>(m_objectType) == 7) {
            if (m_fields->m_hasCachedOpacity && m_fields->m_cachedOpacity == opacity && this->getOpacity() == opacity) {
                return;
            }
        }
        m_fields->m_cachedOpacity = opacity;
        m_fields->m_hasCachedOpacity = true;
        GameObject::setOpacity(opacity);
    }
};

class $modify(AVSOptimizedBGL, GJBaseGameLayer) {
    void processMoveActionsStep(float dt, bool p1) {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        GJBaseGameLayer::processMoveActionsStep(dt, p1);

        if (measure) {
            PerfStats::get().frameTrigMs += (nowSeconds() - t0) * 1000.0;
        }
    }
};

class $modify(AVSOptimizedPlayLayer, PlayLayer) {
    struct Fields {
        Ref<PerfMonitorHUD> m_perfHud;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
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

    void setupHasCompleted() {
        PlayLayer::setupHasCompleted();

        if (g_optimizeObjects.load()) {
            if (auto* engine = FMODAudioEngine::sharedEngine()) {
                auto chkPath = std::string("checkpoint01.ogg");
                if (auto* sys = engine->m_system) {
                    FMOD::Sound* tmp = nullptr;
                    auto full = CCFileUtils::sharedFileUtils()->fullPathForFilename(chkPath.c_str(), false);
                    if (!full.empty()) {
                        if (sys->createSound(full.c_str(), FMOD_DEFAULT | FMOD_CREATESAMPLE, nullptr, &tmp) == FMOD_OK && tmp) {
                            tmp->release();
                        }
                    }
                }
            }
        }

        if (g_optimizeShaders.load()) {
            if (auto* shaderLayer = this->getChildByType<ShaderLayer>(0)) {
                shaderLayer->performCalculations();
            }
        }
    }

    void markCheckpoint() {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        PlayLayer::markCheckpoint();

        if (measure) {
            PerfStats::get().lastCheckpointMs = (nowSeconds() - t0) * 1000.0;
        }
    }

    void updateVisibility(float dt) {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        PlayLayer::updateVisibility(dt);

        bool optObj = g_optimizeObjects.load();
        bool stripGlow = g_reduceGlow.load();
        bool forceLdm = g_forceLdm.load();

        if (optObj || stripGlow || forceLdm) {
            auto winSize = CCDirector::get()->getWinSize();
            float zoom = m_objectLayer ? std::max(0.1f, std::abs(m_objectLayer->getScale())) : 1.f;
            float camX = m_gameState.m_cameraPosition.x;
            float camY = m_gameState.m_cameraPosition.y;
            float viewW = winSize.width / zoom;
            float viewH = winSize.height / zoom;

            float rotPad = std::abs(getCameraAngleDeg(m_gameState)) > 0.5f ? std::max(viewW, viewH) * 0.45f : 0.f;
            float marginX = 110.f / zoom + rotPad;
            float marginY = 110.f / zoom + rotPad;
            float minX = camX - marginX;
            float maxX = camX + viewW + marginX;
            float minY = camY - marginY;
            float maxY = camY + viewH + marginY;

            int count = std::min<int>(m_activeObjectsCount, static_cast<int>(m_activeObjects.size()));
            for (int i = 0; i < count; ++i) {
                auto* obj = m_activeObjects[i];
                if (!obj) continue;

                if (static_cast<int>(obj->m_objectType) != 7) continue;

                if (forceLdm && isObjHighDetail(obj)) {
                    if (obj->isVisible()) obj->setVisible(false);
                    setObjGlowVisible(obj, false);
                    continue;
                }

                if (optObj) {
                    bool zeroScale = std::abs(obj->getScaleX()) < 0.001f || std::abs(obj->getScaleY()) < 0.001f;
                    if (obj->getOpacity() <= 2 || obj->m_isHide || zeroScale) {
                        if (obj->isVisible()) obj->setVisible(false);
                        setObjGlowVisible(obj, false);
                        continue;
                    }

                    auto const& csize = obj->getContentSize();
                    float halfW = csize.width * std::abs(obj->getScaleX()) * 0.5f + 36.f;
                    float halfH = csize.height * std::abs(obj->getScaleY()) * 0.5f + 36.f;
                    float ox = obj->getPositionX();
                    float oy = obj->getPositionY();
                    if (ox + halfW < minX || ox - halfW > maxX || oy + halfH < minY || oy - halfH > maxY) {
                        if (obj->isVisible()) obj->setVisible(false);
                        setObjGlowVisible(obj, false);
                        continue;
                    }

                    if (!obj->isVisible() && !obj->m_isDisabled) {
                        obj->setVisible(true);
                    }
                }

                if (stripGlow) {
                    setObjGlowVisible(obj, false);
                }
            }
        }

        if (measure) {
            PerfStats::get().frameVisMs += (nowSeconds() - t0) * 1000.0;
        }
    }

    void visit() {
        PlayLayer::visit();

        double now = (g_perfMonitor.load() || (m_fields->m_perfHud && m_fields->m_perfHud->isVisible())) ? nowSeconds() : 0.0;
        if (now > 0.0) {
            PerfStats::get().resetFrameAccumulators(now);
            if (m_fields->m_perfHud) {
                m_fields->m_perfHud->tickAndRefresh(now);
            }
        }
    }
};

class $modify(AVSOptimizedLabelBMFont, CCLabelBMFont) {
    void setString(char const* newString, bool needUpdateLabel) {
        if (g_optimizeObjects.load() && newString) {
            if (auto* pl = PlayLayer::get()) {
                if (this->getParent() == pl && this->getChildrenCount() > 0) {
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

class $modify(AVSOptimizedParticles, CCParticleSystemQuad) {
    struct Fields {
        float m_accumDt = 0.f;
        bool m_skipToggle = false;
    };

    bool initWithTotalParticles(unsigned int numberOfParticles, bool p1) {
        if (g_optimizeObjects.load() && numberOfParticles > 64) {
            numberOfParticles = 64;
        }
        return CCParticleSystemQuad::initWithTotalParticles(numberOfParticles, p1);
    }

    void update(float dt) {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        if (g_optimizeObjects.load()) {
            if (auto* pl = PlayLayer::get()) {
                if (this->getParticleCount() == 0 && !this->isActive()) {
                    if (measure) PerfStats::get().framePartMs += (nowSeconds() - t0) * 1000.0;
                    return;
                }

                if (auto* parent = this->getParent()) {
                    if (parent == pl->m_objectLayer) {
                        auto winSize = CCDirector::get()->getWinSize();
                        float zoom = std::max(0.1f, std::abs(pl->m_objectLayer->getScale()));
                        float camX = pl->m_gameState.m_cameraPosition.x;
                        float camY = pl->m_gameState.m_cameraPosition.y;
                        float px = this->getPositionX();
                        float py = this->getPositionY();
                        if (px < camX - 200.f / zoom || px > camX + (winSize.width + 200.f) / zoom ||
                            py < camY - 200.f / zoom || py > camY + (winSize.height + 200.f) / zoom) {
                            if (this->getParticleCount() == 0) {
                                if (measure) PerfStats::get().framePartMs += (nowSeconds() - t0) * 1000.0;
                                return;
                            }
                        }

                        if (dt < 0.025f) {
                            m_fields->m_accumDt += dt;
                            m_fields->m_skipToggle = !m_fields->m_skipToggle;
                            if (m_fields->m_skipToggle) {
                                if (measure) PerfStats::get().framePartMs += (nowSeconds() - t0) * 1000.0;
                                return;
                            }
                            float stepped = m_fields->m_accumDt;
                            m_fields->m_accumDt = 0.f;
                            CCParticleSystemQuad::update(stepped);
                            if (measure) PerfStats::get().framePartMs += (nowSeconds() - t0) * 1000.0;
                            return;
                        }
                    }
                }
            }
        }

        CCParticleSystemQuad::update(dt);

        if (measure) {
            PerfStats::get().framePartMs += (nowSeconds() - t0) * 1000.0;
        }
    }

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
    g_optimizeObjects.store(mod->getSettingValue<bool>("optimize-objects"));
    g_optimizeTriggers.store(mod->getSettingValue<bool>("optimize-triggers"));
    g_reduceGlow.store(mod->getSettingValue<bool>("reduce-object-glow"));
    g_forceLdm.store(mod->getSettingValue<bool>("force-ldm-objects"));
    g_perfMonitor.store(mod->getSettingValue<bool>("perf-monitor"));

    geode::listenForSettingChanges<bool>("optimize-shaders", [](bool val) {
        g_optimizeShaders.store(val);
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
