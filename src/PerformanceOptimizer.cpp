#include <Geode/Geode.hpp>
#include <Geode/modify/CCGLProgram.hpp>
#include <Geode/modify/ShaderLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/CCParticleSystemQuad.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>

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

        bool anyVisibleEffect = false;
        if constexpr (requires { m_state.m_radialBlurValue; }) {
            if (!isNearZero(m_state.m_radialBlurValue)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_motionBlurValue; }) {
            if (!isNearZero(m_state.m_motionBlurValue)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_bulgeValue; }) {
            if (!isNearZero(m_state.m_bulgeValue)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_pinchTargetX; m_state.m_pinchTargetY; }) {
            if (!isNearZero(m_state.m_pinchTargetX) || !isNearZero(m_state.m_pinchTargetY)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_chromaticTargetX; m_state.m_chromaticTargetY; }) {
            if (!isNearZero(m_state.m_chromaticTargetX) || !isNearZero(m_state.m_chromaticTargetY)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_grayscaleValue; }) {
            if (!isNearZero(m_state.m_grayscaleValue)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_invertColorEditRGB; }) {
            if (!isNearZero(m_state.m_invertColorEditRGB)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_hueShiftDegrees; }) {
            if (!isNearZero(m_state.m_hueShiftDegrees)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_splitTargetRows; m_state.m_splitTargetCols; }) {
            if (!isNearZero(m_state.m_splitTargetRows) || !isNearZero(m_state.m_splitTargetCols)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_pixelateTargetX; m_state.m_pixelateTargetY; }) {
            if (!isNearZero(m_state.m_pixelateTargetX) || !isNearZero(m_state.m_pixelateTargetY)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_lensCircleSize; }) {
            if (!isNearZero(m_state.m_lensCircleSize)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_glitchBot; m_state.m_glitchTop; }) {
            if (!isNearZero(m_state.m_glitchBot) || !isNearZero(m_state.m_glitchTop)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_cGStrength; }) {
            if (!isNearZero(m_state.m_cGStrength)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_sepiaValue; }) {
            if (!isNearZero(m_state.m_sepiaValue)) anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_colorChangeCR; m_state.m_colorChangeCG; m_state.m_colorChangeCB; m_state.m_colorChangeBR; m_state.m_colorChangeBG; m_state.m_colorChangeBB; }) {
            if (!isNearZero(m_state.m_colorChangeCR - 1.f) || !isNearZero(m_state.m_colorChangeCG - 1.f) || !isNearZero(m_state.m_colorChangeCB - 1.f) ||
                !isNearZero(m_state.m_colorChangeBR) || !isNearZero(m_state.m_colorChangeBG) || !isNearZero(m_state.m_colorChangeBB)) {
                anyVisibleEffect = true;
            }
        }
        if (this->getActionManager() && this->getActionManager()->numberOfRunningActionsInTarget(this) > 0) {
            anyVisibleEffect = true;
        }
        if constexpr (requires { m_state.m_shockWaveTime; }) {
            if (m_state.m_shockWaveTime > 0.f) anyVisibleEffect = true;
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
                        auto camX = pl->m_gameState.m_cameraPosition2.x;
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