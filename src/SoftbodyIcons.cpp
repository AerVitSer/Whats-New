#include <Geode/Geode.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

using namespace geode::prelude;

namespace {
    constexpr int kGrid = 5;
    constexpr int kVertCount = kGrid * kGrid;
    constexpr int kIndexCount = (kGrid - 1) * (kGrid - 1) * 6;
    constexpr float kCaptureSizePt = 84.f;
    constexpr float kHalfSizePt = kCaptureSizePt * 0.5f;
    constexpr float kMaxOffsetPt = 16.f;
    constexpr float kPi = 3.14159265f;

    std::atomic<bool> g_softbodyEnabled{ false };
    std::atomic<float> g_softbodyIntensity{ 1.0f };
    std::atomic<float> g_softbodyElasticity{ 1.0f };

    float wrapAngleDeltaDeg(float delta) {
        while (delta > 180.f) delta -= 360.f;
        while (delta < -180.f) delta += 360.f;
        return delta;
    }

    struct SoftVertex {
        ccVertex2F pos;
        ccColor4B col;
        ccTex2F tex;
    };

    std::array<GLushort, kIndexCount> buildMeshIndices() {
        std::array<GLushort, kIndexCount> out{};
        size_t p = 0;
        for (int y = 0; y < kGrid - 1; ++y) {
            for (int x = 0; x < kGrid - 1; ++x) {
                GLushort i0 = static_cast<GLushort>(y * kGrid + x);
                GLushort i1 = static_cast<GLushort>(i0 + 1);
                GLushort i2 = static_cast<GLushort>(i0 + kGrid);
                GLushort i3 = static_cast<GLushort>(i2 + 1);
                out[p++] = i0;
                out[p++] = i1;
                out[p++] = i2;
                out[p++] = i1;
                out[p++] = i3;
                out[p++] = i2;
            }
        }
        return out;
    }

    class SoftbodyMeshNode : public CCNode {
    public:
        Ref<CCRenderTexture> m_rt;
        std::array<float, kVertCount> m_ox{};
        std::array<float, kVertCount> m_oy{};
        std::array<float, kVertCount> m_vx{};
        std::array<float, kVertCount> m_vy{};

        float m_wStrainX = 0.f;
        float m_wStrainVelX = 0.f;
        float m_wStrainY = 0.f;
        float m_wStrainVelY = 0.f;
        float m_wInertiaX = 0.f;
        float m_wInertiaVelX = 0.f;
        float m_wInertiaY = 0.f;
        float m_wInertiaVelY = 0.f;
        float m_angWhip = 0.f;
        float m_angWhipVel = 0.f;

        float m_prevPosX = 0.f;
        float m_prevPosY = 0.f;
        float m_prevVelX = 0.f;
        float m_prevVelY = 0.f;
        float m_prevRotDeg = 0.f;
        float m_prevAngVel = 0.f;
        bool m_wasOnGround = false;
        bool m_wasUpsideDown = false;
        bool m_wasSideways = false;
        bool m_hasPrevState = false;
        GLubyte m_opacity = 255;

        static SoftbodyMeshNode* create() {
            auto* ret = new SoftbodyMeshNode();
            if (ret && ret->init()) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }

        bool init() override {
            if (!CCNode::init()) return false;
            this->setAnchorPoint({ 0.f, 0.f });
            this->setContentSize({ 0.f, 0.f });
            return true;
        }

        void ensureRenderTarget() {
            if (!m_rt) {
                m_rt = CCRenderTexture::create(
                    static_cast<int>(kCaptureSizePt),
                    static_cast<int>(kCaptureSizePt),
                    kCCTexture2DPixelFormat_RGBA8888
                );
            }
        }

        void resetPhysics() {
            m_ox.fill(0.f);
            m_oy.fill(0.f);
            m_vx.fill(0.f);
            m_vy.fill(0.f);
            m_wStrainX = 0.f;
            m_wStrainVelX = 0.f;
            m_wStrainY = 0.f;
            m_wStrainVelY = 0.f;
            m_wInertiaX = 0.f;
            m_wInertiaVelX = 0.f;
            m_wInertiaY = 0.f;
            m_wInertiaVelY = 0.f;
            m_angWhip = 0.f;
            m_angWhipVel = 0.f;
            m_hasPrevState = false;
        }

        void stepPhysics(PlayerObject* player, float dt) {
            if (!player || !player->m_mainLayer) return;

            float intensity = std::clamp(g_softbodyIntensity.load(), 0.2f, 2.5f);
            float elasticity = std::clamp(g_softbodyElasticity.load(), 0.1f, 2.0f);
            float stepDt = std::clamp(dt, 0.001f, 0.045f);

            float posX = player->getPositionX();
            float posY = player->getPositionY();
            float rotDeg = player->m_mainLayer->getRotation();
            bool onGround = player->m_isOnGround;
            bool upsideDown = player->m_isUpsideDown;
            bool sideways = player->m_isSideways;

            if (!m_hasPrevState) {
                m_prevPosX = posX;
                m_prevPosY = posY;
                m_prevVelX = 0.f;
                m_prevVelY = static_cast<float>(player->m_yVelocity) * 60.f;
                m_prevRotDeg = rotDeg;
                m_prevAngVel = 0.f;
                m_wasOnGround = onGround;
                m_wasUpsideDown = upsideDown;
                m_wasSideways = sideways;
                m_hasPrevState = true;
            }

            float velX = (posX - m_prevPosX) / stepDt;
            float worldPosVelY = (posY - m_prevPosY) / stepDt;
            float gdVelY = static_cast<float>(player->m_yVelocity) * 52.f;
            float velY = 0.55f * worldPosVelY + 0.45f * gdVelY;

            float accelX = (velX - m_prevVelX) / stepDt;
            float accelY = (velY - m_prevVelY) / stepDt;

            float dRot = wrapAngleDeltaDeg(rotDeg - m_prevRotDeg);
            float angVel = dRot / stepDt;
            float angAccel = (angVel - m_prevAngVel) / stepDt;

            if (onGround && !m_wasOnGround) {
                if (sideways) {
                    float impact = std::clamp(std::abs(m_prevVelX) * 0.0011f, 0.14f, 0.45f) * intensity;
                    m_wStrainVelX -= impact * 18.f * (0.7f + 0.3f * elasticity);
                } else {
                    float impact = std::clamp(std::abs(m_prevVelY) * 0.0011f, 0.14f, 0.45f) * intensity;
                    m_wStrainVelY -= impact * 18.f * (0.7f + 0.3f * elasticity);
                }
            } else if (!onGround && m_wasOnGround) {
                if (sideways) {
                    m_wStrainVelX += 4.8f * intensity;
                } else {
                    m_wStrainVelY += 4.8f * intensity;
                }
            }

            if (upsideDown != m_wasUpsideDown || sideways != m_wasSideways) {
                m_wStrainVelY -= 4.2f * intensity;
                m_wInertiaVelX += std::clamp(-velX * 0.004f, -4.f, 4.f) * intensity;
            }

            bool reversedX = (m_prevVelX * velX) < -2500.f;
            bool suddenStopX = std::abs(m_prevVelX) > 90.f && std::abs(velX) < 25.f;
            if (reversedX) {
                float dirImpulse = std::clamp((velX - m_prevVelX) * 0.009f, -9.f, 9.f) * intensity;
                m_wInertiaVelX -= dirImpulse;
                m_wStrainVelX -= std::abs(dirImpulse) * 0.7f;
            } else if (suddenStopX) {
                float stopImpulse = std::clamp(m_prevVelX * 0.014f, -7.f, 7.f) * intensity;
                m_wInertiaVelX += stopImpulse;
                m_wStrainVelX -= std::abs(stopImpulse) * 0.55f;
            }

            float targetInertiaX = std::clamp((-accelX * 0.00014f - velX * 0.00028f) * intensity, -0.45f, 0.45f);
            float targetInertiaY = std::clamp((-accelY * 0.00015f - velY * 0.00025f) * intensity, -0.45f, 0.45f);
            float targetAngWhip = std::clamp((-angAccel * 0.000045f - angVel * 0.00022f) * intensity, -0.35f, 0.35f);

            float angleRad = CC_DEGREES_TO_RADIANS(rotDeg);
            float cosA = std::cos(angleRad);
            float sinA = std::sin(angleRad);

            constexpr int kSubsteps = 4;
            float subDt = stepDt / static_cast<float>(kSubsteps);
            float modeStiffness = 210.f / std::pow(intensity, 0.60f);
            float modeDamping = 14.5f / std::pow(elasticity, 0.80f);
            float vertStiffness = 290.f / std::pow(intensity, 0.50f);
            float vertDamping = 18.0f / std::pow(elasticity, 0.75f);

            for (int s = 0; s < kSubsteps; ++s) {
                m_wStrainVelX += (-modeStiffness * m_wStrainX - modeDamping * m_wStrainVelX) * subDt;
                m_wStrainX = std::clamp(m_wStrainX + m_wStrainVelX * subDt, -0.42f, 0.42f);

                m_wStrainVelY += (-modeStiffness * m_wStrainY - modeDamping * m_wStrainVelY) * subDt;
                m_wStrainY = std::clamp(m_wStrainY + m_wStrainVelY * subDt, -0.42f, 0.42f);

                m_wInertiaVelX += ((targetInertiaX - m_wInertiaX) * modeStiffness * 0.85f - modeDamping * m_wInertiaVelX) * subDt;
                m_wInertiaX = std::clamp(m_wInertiaX + m_wInertiaVelX * subDt, -0.48f, 0.48f);

                m_wInertiaVelY += ((targetInertiaY - m_wInertiaY) * modeStiffness * 0.85f - modeDamping * m_wInertiaVelY) * subDt;
                m_wInertiaY = std::clamp(m_wInertiaY + m_wInertiaVelY * subDt, -0.48f, 0.48f);

                m_angWhipVel += ((targetAngWhip - m_angWhip) * modeStiffness * 0.75f - modeDamping * m_angWhipVel) * subDt;
                m_angWhip = std::clamp(m_angWhip + m_angWhipVel * subDt, -0.38f, 0.38f);

                float worldScaleY = 1.f + m_wStrainY - m_wStrainX * 0.45f;
                float worldScaleX = (1.f + m_wStrainX) / std::sqrt(std::max(0.50f, 1.f + m_wStrainY));
                worldScaleX = std::clamp(worldScaleX, 0.58f, 1.55f);
                worldScaleY = std::clamp(worldScaleY, 0.58f, 1.55f);

                for (int j = 0; j < kGrid; ++j) {
                    float v = static_cast<float>(j) / static_cast<float>(kGrid - 1);
                    float yNorm = v * 2.f - 1.f;
                    for (int i = 0; i < kGrid; ++i) {
                        int idx = j * kGrid + i;
                        float u = static_cast<float>(i) / static_cast<float>(kGrid - 1);
                        float xNorm = u * 2.f - 1.f;

                        float rx = xNorm * kHalfSizePt;
                        float ry = yNorm * kHalfSizePt;

                        float wx = rx * cosA + ry * sinA;
                        float wy = -rx * sinA + ry * cosA;

                        float wxNorm = wx / kHalfSizePt;
                        float wyNorm = wy / kHalfSizePt;

                        float bulgeX = 1.f + (worldScaleX - 1.f) * (0.65f + 0.35f * std::cos(wyNorm * kPi * 0.5f));
                        float bulgeY = 1.f + (worldScaleY - 1.f) * (0.65f + 0.35f * std::cos(wxNorm * kPi * 0.5f));

                        float defWx = wx * bulgeX + m_wInertiaX * (wyNorm * 14.f) + m_wInertiaX * (std::abs(wxNorm) * 4.f);
                        float defWy = wy * bulgeY + m_wInertiaY * (wxNorm * 11.f) + m_wInertiaY * (std::abs(wyNorm) * 4.f);

                        float dwx = defWx - wx;
                        float dwy = defWy - wy;

                        float localDx = dwx * cosA - dwy * sinA;
                        float localDy = dwx * sinA + dwy * cosA;

                        float r2 = xNorm * xNorm + yNorm * yNorm;
                        localDx += -yNorm * m_angWhip * (5.f + 4.f * r2);
                        localDy += xNorm * m_angWhip * (5.f + 4.f * r2);

                        float tx = std::clamp(localDx, -kMaxOffsetPt, kMaxOffsetPt);
                        float ty = std::clamp(localDy, -kMaxOffsetPt, kMaxOffsetPt);

                        m_vx[idx] += ((tx - m_ox[idx]) * vertStiffness - m_vx[idx] * vertDamping) * subDt;
                        m_vy[idx] += ((ty - m_oy[idx]) * vertStiffness - m_vy[idx] * vertDamping) * subDt;

                        m_ox[idx] += m_vx[idx] * subDt;
                        m_oy[idx] += m_vy[idx] * subDt;
                    }
                }

                for (int pass = 0; pass < 2; ++pass) {
                    auto prevOx = m_ox;
                    auto prevOy = m_oy;
                    for (int j = 0; j < kGrid; ++j) {
                        for (int i = 0; i < kGrid; ++i) {
                            int idx = j * kGrid + i;
                            float sumX = 0.f;
                            float sumY = 0.f;
                            int count = 0;
                            if (i > 0) {
                                sumX += prevOx[idx - 1];
                                sumY += prevOy[idx - 1];
                                ++count;
                            }
                            if (i + 1 < kGrid) {
                                sumX += prevOx[idx + 1];
                                sumY += prevOy[idx + 1];
                                ++count;
                            }
                            if (j > 0) {
                                sumX += prevOx[idx - kGrid];
                                sumY += prevOy[idx - kGrid];
                                ++count;
                            }
                            if (j + 1 < kGrid) {
                                sumX += prevOx[idx + kGrid];
                                sumY += prevOy[idx + kGrid];
                                ++count;
                            }
                            if (count > 0) {
                                float avgX = sumX / static_cast<float>(count);
                                float avgY = sumY / static_cast<float>(count);
                                m_ox[idx] = std::clamp(prevOx[idx] * 0.72f + avgX * 0.28f, -kMaxOffsetPt, kMaxOffsetPt);
                                m_oy[idx] = std::clamp(prevOy[idx] * 0.72f + avgY * 0.28f, -kMaxOffsetPt, kMaxOffsetPt);
                            }
                        }
                    }
                }
            }

            m_prevPosX = posX;
            m_prevPosY = posY;
            m_prevVelX = velX;
            m_prevVelY = velY;
            m_prevRotDeg = rotDeg;
            m_prevAngVel = angVel;
            m_wasOnGround = onGround;
            m_wasUpsideDown = upsideDown;
            m_wasSideways = sideways;
        }

        void captureIcon(PlayerObject* player) {
            if (!player || !player->m_mainLayer) return;

            ensureRenderTarget();
            if (!m_rt) return;

            auto* mainLayer = player->m_mainLayer;
            CCPoint origPos = mainLayer->getPosition();
            float origRot = mainLayer->getRotation();
            float origScaleX = mainLayer->getScaleX();
            float origScaleY = mainLayer->getScaleY();
            float origSkewX = mainLayer->getSkewX();
            float origSkewY = mainLayer->getSkewY();

            mainLayer->setVisible(true);
            mainLayer->setPosition({ kHalfSizePt, kHalfSizePt });
            mainLayer->setRotation(0.f);
            mainLayer->setScaleX(origScaleX < 0.f ? -1.f : 1.f);
            mainLayer->setScaleY(origScaleY < 0.f ? -1.f : 1.f);
            mainLayer->setSkewX(0.f);
            mainLayer->setSkewY(0.f);

            m_rt->beginWithClear(0.f, 0.f, 0.f, 0.f);
            mainLayer->visit();
            m_rt->end();

            mainLayer->setPosition(origPos);
            mainLayer->setRotation(origRot);
            mainLayer->setScaleX(origScaleX);
            mainLayer->setScaleY(origScaleY);
            mainLayer->setSkewX(origSkewX);
            mainLayer->setSkewY(origSkewY);
            mainLayer->setVisible(false);

            this->setPosition(origPos);
            this->setRotation(origRot);
            this->setScaleX(std::abs(origScaleX));
            this->setScaleY(std::abs(origScaleY));
            m_opacity = player->getOpacity();
        }

        void draw() override {
            if (!m_rt || !m_rt->getSprite()) return;
            auto* tex = m_rt->getSprite()->getTexture();
            if (!tex) return;

            auto* shader = CCShaderCache::sharedShaderCache()->programForKey(kCCShader_PositionTextureColor);
            if (!shader) return;

            static const auto kIndices = buildMeshIndices();
            std::array<SoftVertex, kVertCount> verts{};

            GLubyte a = m_opacity;
            ccColor4B vertColor = { a, a, a, a };

            for (int j = 0; j < kGrid; ++j) {
                float v = static_cast<float>(j) / static_cast<float>(kGrid - 1);
                float baseY = (v * 2.f - 1.f) * kHalfSizePt;
                for (int i = 0; i < kGrid; ++i) {
                    int idx = j * kGrid + i;
                    float u = static_cast<float>(i) / static_cast<float>(kGrid - 1);
                    float baseX = (u * 2.f - 1.f) * kHalfSizePt;
                    verts[idx] = {
                        { baseX + m_ox[idx], baseY + m_oy[idx] },
                        vertColor,
                        { u, v }
                    };
                }
            }

            shader->use();
            shader->setUniformsForBuiltins();
            ccGLBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            ccGLBindTexture2D(tex->getName());
            ccGLEnableVertexAttribs(kCCVertexAttribFlag_PosColorTex);

            glVertexAttribPointer(kCCVertexAttrib_Position, 2, GL_FLOAT, GL_FALSE, sizeof(SoftVertex), &verts[0].pos);
            glVertexAttribPointer(kCCVertexAttrib_Color, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(SoftVertex), &verts[0].col);
            glVertexAttribPointer(kCCVertexAttrib_TexCoords, 2, GL_FLOAT, GL_FALSE, sizeof(SoftVertex), &verts[0].tex);

            glDrawElements(GL_TRIANGLES, kIndexCount, GL_UNSIGNED_SHORT, kIndices.data());
            CC_INCREMENT_GL_DRAWS(1);
        }
    };
}

class $modify(AVSSoftbodyPlayer, PlayerObject) {
    struct Fields {
        Ref<SoftbodyMeshNode> m_meshNode;
    };

    void ensureMeshNode() {
        if (!m_fields->m_meshNode) {
            auto* node = SoftbodyMeshNode::create();
            node->setID("avs-softbody-mesh"_spr);
            node->setVisible(false);
            this->addChild(node, m_mainLayer ? m_mainLayer->getZOrder() : 1);
            m_fields->m_meshNode = node;
        }
    }

    void restoreVanilla() {
        if (m_mainLayer) {
            m_mainLayer->setVisible(true);
        }
        if (m_fields->m_meshNode) {
            m_fields->m_meshNode->setVisible(false);
            m_fields->m_meshNode->resetPhysics();
        }
    }

    void updateSoftbodyFrame(float dt) {
        if (!g_softbodyEnabled.load() || m_isDead || !this->isVisible() || !m_mainLayer) {
            restoreVanilla();
            return;
        }

        ensureMeshNode();
        auto* mesh = m_fields->m_meshNode.data();
        if (!mesh) return;

        mesh->stepPhysics(this, dt);
        mesh->captureIcon(this);
        mesh->setVisible(true);
    }

    void playerDestroyed(bool p0) {
        restoreVanilla();
        PlayerObject::playerDestroyed(p0);
    }

    void resetObject() {
        PlayerObject::resetObject();
        if (m_fields->m_meshNode) {
            m_fields->m_meshNode->resetPhysics();
        }
    }
};

class $modify(AVSSoftbodyBaseGameLayer, GJBaseGameLayer) {
    void update(float dt) {
        GJBaseGameLayer::update(dt);

        if (m_player1) {
            static_cast<AVSSoftbodyPlayer*>(m_player1)->updateSoftbodyFrame(dt);
        }
        if (m_player2) {
            if (m_gameState.m_isDualMode) {
                static_cast<AVSSoftbodyPlayer*>(m_player2)->updateSoftbodyFrame(dt);
            } else {
                static_cast<AVSSoftbodyPlayer*>(m_player2)->restoreVanilla();
            }
        }
    }
};

$on_mod(Loaded) {
    auto* mod = Mod::get();
    g_softbodyEnabled.store(mod->getSettingValue<bool>("softbody-icons"));
    g_softbodyIntensity.store(static_cast<float>(mod->getSettingValue<double>("softbody-intensity")));
    g_softbodyElasticity.store(static_cast<float>(mod->getSettingValue<double>("softbody-elasticity")));

    geode::listenForSettingChanges<bool>("softbody-icons", [](bool val) {
        g_softbodyEnabled.store(val);
    });
    geode::listenForSettingChanges<double>("softbody-intensity", [](double val) {
        g_softbodyIntensity.store(static_cast<float>(val));
    });
    geode::listenForSettingChanges<double>("softbody-elasticity", [](double val) {
        g_softbodyElasticity.store(static_cast<float>(val));
    });
}