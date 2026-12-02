#include <Geode/Geode.hpp>
#include <Geode/modify/CCGLProgram.hpp>
#include <Geode/modify/ShaderLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/CCParticleSystemQuad.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>

using namespace geode::prelude;

namespace {
    std::atomic<bool> g_optimizeShaders{ true };
    std::atomic<bool> g_optimizeObjects{ true };
    std::atomic<bool> g_reduceGlow{ false };
    std::atomic<bool> g_forceLdm{ false };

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
        if (g_optimizeShaders.load() && this->isVisible() && !m_state.m_usesShaders) {
            bool hadSpriteVis = m_sprite ? m_sprite->isVisible() : false;
            if (m_sprite) m_sprite->setVisible(false);
            CCNode::visit();
            if (m_sprite) m_sprite->setVisible(hadSpriteVis);
            return;
        }
        ShaderLayer::visit();
    }
};

class $modify(AVSOptimizedPlayLayer, PlayLayer) {
    void updateVisibility(float dt) {
        PlayLayer::updateVisibility(dt);

        bool optObj = g_optimizeObjects.load();
        bool stripGlow = g_reduceGlow.load();
        bool forceLdm = g_forceLdm.load();
        if (!optObj && !stripGlow && !forceLdm) return;

        auto winSize = CCDirector::get()->getWinSize();
        float zoom = m_objectLayer ? std::max(0.1f, std::abs(m_objectLayer->getScale())) : 1.f;
        float camX = m_gameState.m_cameraPosition.x;
        float camY = m_gameState.m_cameraPosition.y;
        float viewW = winSize.width / zoom;
        float viewH = winSize.height / zoom;
        float marginX = 110.f / zoom;
        float marginY = 110.f / zoom;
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
                if (obj->getOpacity() == 0 || obj->m_isHide || zeroScale) {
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
        if (g_optimizeObjects.load()) {
            if (auto* pl = PlayLayer::get()) {
                if (this->getParticleCount() == 0 && !this->isActive()) {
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
                            if (this->getParticleCount() == 0) return;
                        }

                        if (dt < 0.025f) {
                            m_fields->m_accumDt += dt;
                            m_fields->m_skipToggle = !m_fields->m_skipToggle;
                            if (m_fields->m_skipToggle) return;
                            float stepped = m_fields->m_accumDt;
                            m_fields->m_accumDt = 0.f;
                            CCParticleSystemQuad::update(stepped);
                            return;
                        }
                    }
                }
            }
        }

        CCParticleSystemQuad::update(dt);
    }

    void draw() {
        if (g_optimizeObjects.load()) {
            if (!this->isVisible() || this->getParticleCount() == 0 || this->getOpacity() == 0) return;
        }
        CCParticleSystemQuad::draw();
    }
};

$on_mod(Loaded) {
    auto* mod = Mod::get();
    g_optimizeShaders.store(mod->getSettingValue<bool>("optimize-shaders"));
    g_optimizeObjects.store(mod->getSettingValue<bool>("optimize-objects"));
    g_reduceGlow.store(mod->getSettingValue<bool>("reduce-object-glow"));
    g_forceLdm.store(mod->getSettingValue<bool>("force-ldm-objects"));

    geode::listenForSettingChanges<bool>("optimize-shaders", [](bool val) {
        g_optimizeShaders.store(val);
    });
    geode::listenForSettingChanges<bool>("optimize-objects", [](bool val) {
        g_optimizeObjects.store(val);
    });
    geode::listenForSettingChanges<bool>("reduce-object-glow", [](bool val) {
        g_reduceGlow.store(val);
    });
    geode::listenForSettingChanges<bool>("force-ldm-objects", [](bool val) {
        g_forceLdm.store(val);
    });
}
