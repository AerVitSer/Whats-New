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

    void replaceAll(std::string& str, std::string const& from, std::string const& to) {
        if (from.empty()) return;
        size_t pos = 0;
        while ((pos = str.find(from, pos)) != std::string::npos) {
            str.replace(pos, from.size(), to);
            pos += to.size();
        }
    }

    std::string optimizeGDShaderFragment(std::string src) {
        if (src.find("_textureScale") == std::string::npos &&
            src.find("_radialBlur") == std::string::npos &&
            src.find("_motionBlur") == std::string::npos) {
            return src;
        }

        if (src.find("precision highp float;") != std::string::npos) {
            replaceAll(
                src,
                "precision highp float;",
                "#ifdef GL_ES\nprecision mediump float;\n#endif"
            );
            replaceAll(src, "varying vec2 v_texCoord;", "varying highp vec2 v_texCoord;");
        }

        replaceAll(src, "i < 16", "i < 8");
        replaceAll(src, "i < 12", "i < 6");
        replaceAll(src, "i < 10", "i < 5");
        replaceAll(src, "i <= 16", "i <= 8");
        replaceAll(src, "i <= 12", "i <= 6");
        replaceAll(src, "16.0", "8.0");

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
};

class $modify(AVSOptimizedPlayLayer, PlayLayer) {
    void updateVisibility(float dt) {
        PlayLayer::updateVisibility(dt);
        if (!g_optimizeObjects.load()) return;

        int count = std::min<int>(m_activeObjectsCount, static_cast<int>(m_activeObjects.size()));
        for (int i = 0; i < count; ++i) {
            auto* obj = m_activeObjects[i];
            if (!obj) continue;

            if (static_cast<int>(obj->m_objectType) != 7) continue;

            if (obj->getOpacity() == 0 || obj->m_isHide) {
                if (obj->isVisible()) {
                    obj->setVisible(false);
                }
            } else if (!obj->isVisible() && !obj->m_isDisabled) {
                obj->setVisible(true);
            }
        }
    }
};

class $modify(AVSOptimizedParticles, CCParticleSystemQuad) {
    void update(float dt) {
        if (g_optimizeObjects.load()) {
            if (this->getTotalParticles() > 120) {
                this->setTotalParticles(120);
            }

            if (auto* pl = PlayLayer::get()) {
                if (this->getParticleCount() == 0 && !this->isActive()) {
                    return;
                }
                if (auto* parent = this->getParent()) {
                    if (parent == pl->m_objectLayer) {
                        auto winSize = CCDirector::get()->getWinSize();
                        auto camX = pl->m_gameState.m_cameraPosition.x;
                        float px = this->getPositionX();
                        if (px < camX - 260.f || px > camX + winSize.width + 260.f) {
                            if (this->getParticleCount() == 0) return;
                        }
                    }
                }
            }
        }

        CCParticleSystemQuad::update(dt);
    }

    void draw() {
        if (g_optimizeObjects.load()) {
            if (!this->isVisible() || this->getParticleCount() == 0) return;
        }
        CCParticleSystemQuad::draw();
    }
};

$on_mod(Loaded) {
    auto* mod = Mod::get();
    g_optimizeShaders.store(mod->getSettingValue<bool>("optimize-shaders"));
    g_optimizeObjects.store(mod->getSettingValue<bool>("optimize-objects"));

    geode::listenForSettingChanges<bool>("optimize-shaders", [](bool val) {
        g_optimizeShaders.store(val);
    });
    geode::listenForSettingChanges<bool>("optimize-objects", [](bool val) {
        g_optimizeObjects.store(val);
    });
}
