#include <Geode/Geode.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <algorithm>
#include <array>
#include <cmath>

using namespace geode::prelude;

namespace {
    constexpr int kGrid = 5;
    constexpr int kVertCount = kGrid * kGrid;
    constexpr int kIndexCount = (kGrid - 1) * (kGrid - 1) * 6;
    constexpr float kCaptureSizePt = 84.f;
    constexpr float kHalfSizePt = kCaptureSizePt * 0.5f;
    constexpr float kMaxOffsetPt = 13.f;
    constexpr float kPi = 3.14159265f;

    bool isSoftbodyEnabled() {
        return Mod::get()->getSettingValue<bool>("softbody-icons");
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

        float m_squash = 0.f;
        float m_squashVel = 0.f;
        float m_shearX = 0.f;
        float m_shearVelX = 0.f;
        float m_shearY = 0.f;
        float m_shearVelY = 0.f;

        double m_prevVelY = 0.0;
        float m_prevPosX = 0.f;
        bool m_wasOnGround = false;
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
            m_squash = 0.f;
            m_squashVel = 0.f;
            m_shearX = 0.f;
            m_shearVelX = 0.f;
            m_shearY = 0.f;
            m_shearVelY = 0.f;
            m_hasPrevState = false;
        }

        void stepPhysics(PlayerObject* player, float dt) {
            if (!player || !player->m_mainLayer) return;

            float stepDt = std::clamp(dt, 0.001f, 0.045f);

            float posX = player->getPositionX();
            double velY = player->m_yVelocity;
            bool onGround = player->m_isOnGround;

            if (!m_hasPrevState) {
                m_prevVelY = velY;
                m_prevPosX = posX;
                m_wasOnGround = onGround;
                m_hasPrevState = true;
            }

            float velX = (posX - m_prevPosX) / stepDt;
            float accelY = static_cast<float>((velY - m_prevVelY) / stepDt);

            if (onGround && !m_wasOnGround) {
                float impact = std::clamp(static_cast<float>(std::abs(m_prevVelY)) * 0.032f, 0.14f, 0.42f);
                m_squashVel -= impact * 18.f;
            } else if (!onGround && m_wasOnGround) {
                m_squashVel += 5.5f;
            }

            if (std::abs(accelY) > 120.f) {
                float impulse = std::clamp(accelY * 0.00055f, -0.25f, 0.25f);
                m_squashVel += impulse * 14.f;
            }

            float angleRad = CC_DEGREES_TO_RADIANS(player->m_mainLayer->getRotation());
            float cosA = std::cos(angleRad);
            float sinA = std::sin(angleRad);

            float worldForceX = std::clamp(-velX * 0.00045f, -0.25f, 0.25f);
            float worldForceY = std::clamp(static_cast<float>(-velY) * 0.015f, -0.30f, 0.30f);

            float localForceX = worldForceX * cosA - worldForceY * sinA;
            float localForceY = worldForceX * sinA + worldForceY * cosA;

            constexpr int kSubsteps = 3;
            float subDt = stepDt / static_cast<float>(kSubsteps);
            constexpr float kModeStiffness = 190.f;
            constexpr float kModeDamping = 14.f;
            constexpr float kVertStiffness = 260.f;
            constexpr float kVertDamping = 18.f;

            for (int s = 0; s < kSubsteps; ++s) {
                m_squashVel += (-kModeStiffness * m_squash - kModeDamping * m_squashVel) * subDt;
                m_squash = std::clamp(m_squash + m_squashVel * subDt, -0.40f, 0.40f);

                m_shearVelX += (localForceX * kModeStiffness * 0.45f - kModeStiffness * m_shearX - kModeDamping * m_shearVelX) * subDt;
                m_shearX = std::clamp(m_shearX + m_shearVelX * subDt, -0.35f, 0.35f);

                m_shearVelY += (localForceY * kModeStiffness * 0.35f - kModeStiffness * m_shearY - kModeDamping * m_shearVelY) * subDt;
                m_shearY = std::clamp(m_shearY + m_shearVelY * subDt, -0.35f, 0.35f);

                float sy = 1.f + m_squash;
                float sx = 1.f / std::sqrt(std::max(0.55f, sy));
                float gravSign = player->m_isUpsideDown ? -1.f : 1.f;

                for (int j = 0; j < kGrid; ++j) {
                    float v = static_cast<float>(j) / static_cast<float>(kGrid - 1);
                    float yNorm = v * 2.f - 1.f;
                    float bulge = std::sin(v * kPi);
                    float anchorFactor = gravSign > 0.f ? v : (1.f - v);

                    for (int i = 0; i < kGrid; ++i) {
                        int idx = j * kGrid + i;
                        float u = static_cast<float>(i) / static_cast<float>(kGrid - 1);
                        float xNorm = u * 2.f - 1.f;

                        float restX = xNorm * kHalfSizePt;
                        float restY = yNorm * kHalfSizePt;

                        float bulgeFactor = 1.f + (sx - 1.f) * (0.55f + 0.65f * bulge);
                        float targetWorldX = restX * bulgeFactor + m_shearX * (anchorFactor * 16.f);
                        float targetWorldY = restY * sy + m_shearY * (xNorm * 8.f);

                        float tx = std::clamp(targetWorldX - restX, -kMaxOffsetPt, kMaxOffsetPt);
                        float ty = std::clamp(targetWorldY - restY, -kMaxOffsetPt, kMaxOffsetPt);

                        m_vx[idx] += ((tx - m_ox[idx]) * kVertStiffness - m_vx[idx] * kVertDamping) * subDt;
                        m_vy[idx] += ((ty - m_oy[idx]) * kVertStiffness - m_vy[idx] * kVertDamping) * subDt;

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
                                m_ox[idx] = std::clamp(prevOx[idx] * 0.78f + avgX * 0.22f, -kMaxOffsetPt, kMaxOffsetPt);
                                m_oy[idx] = std::clamp(prevOy[idx] * 0.78f + avgY * 0.22f, -kMaxOffsetPt, kMaxOffsetPt);
                            }
                        }
                    }
                }
            }

            m_prevVelY = velY;
            m_prevPosX = posX;
            m_wasOnGround = onGround;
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
        if (!isSoftbodyEnabled() || m_isDead || !this->isVisible() || !m_mainLayer) {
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