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
    constexpr float kCaptureSizePt = 96.f;
    constexpr float kHalfSizePt = kCaptureSizePt * 0.5f;
    constexpr float kMaxOffsetPt = 28.f;
    constexpr float kPi = 3.14159265f;

    std::atomic<bool> g_softbodyEnabled{ false };
    std::atomic<float> g_softbodyIntensity{ 1.0f };
    std::atomic<float> g_softbodyElasticity{ 1.0f };
    std::atomic<float> g_softbodyGravity{ 1.0f };
    std::atomic<float> g_softbodyVelStretch{ 1.0f };
    std::atomic<float> g_softbodyMomentum{ 1.0f };
    std::atomic<float> g_softbodyDamping{ 1.0f };

    float wrapAngleDeltaDeg(float delta) {
        while (delta > 180.f) delta -= 360.f;
        while (delta < -180.f) delta += 360.f;
        return delta;
    }

    template <typename P>
    float getPlayerGravityMod(P* p) {
        if constexpr (requires { p->m_gravityMod; }) {
            return static_cast<float>(p->m_gravityMod);
        } else {
            return 1.f;
        }
    }

    template <typename P>
    float getPlayerVehicleScale(P* p) {
        if constexpr (requires { p->m_vehicleSize; }) {
            return std::clamp(static_cast<float>(p->m_vehicleSize), 0.4f, 1.5f);
        } else {
            return 1.f;
        }
    }

    template <typename P>
    CCNode* getDirectChildBatch(P* player, bool robot) {
        if (robot) {
            if constexpr (requires { player->m_robotBatchNode; }) {
                if (player->m_robotBatchNode && player->m_robotBatchNode->getParent() == player) {
                    return player->m_robotBatchNode;
                }
            }
        } else {
            if constexpr (requires { player->m_spiderBatchNode; }) {
                if (player->m_spiderBatchNode && player->m_spiderBatchNode->getParent() == player) {
                    return player->m_spiderBatchNode;
                }
            }
        }
        return nullptr;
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

            float intensity = std::clamp(g_softbodyIntensity.load(), 0.2f, 10.0f);
            float elasticity = std::clamp(g_softbodyElasticity.load(), 0.1f, 8.0f);
            float gravMultSetting = std::clamp(g_softbodyGravity.load(), 0.0f, 4.0f);
            float velStretchSetting = std::clamp(g_softbodyVelStretch.load(), 0.0f, 4.0f);
            float momentumSetting = std::clamp(g_softbodyMomentum.load(), 0.0f, 4.0f);
            float dampingSetting = std::clamp(g_softbodyDamping.load(), 0.2f, 3.0f);

            float stepDt = std::clamp(dt, 0.001f, 0.045f);

            float posX = player->getPositionX();
            float posY = player->getPositionY();
            float playerRotDeg = player->getRotation();
            float mainRotDeg = player->m_mainLayer->getRotation();
            float rotDeg = playerRotDeg + mainRotDeg;
            bool onGround = player->m_isOnGround;
            bool upsideDown = player->m_isUpsideDown;
            bool sideways = player->m_isSideways;
            float gravMod = std::clamp(getPlayerGravityMod(player), 0.1f, 4.0f);
            float gravDir = upsideDown ? -1.f : 1.f;
            float vehScale = getPlayerVehicleScale(player);
            float softScale = std::pow(intensity, 0.72f);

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

            float impactGain = softScale * (0.65f + 0.35f * std::sqrt(gravMod)) * (0.75f + 0.25f * std::sqrt(elasticity));
            if (onGround && !m_wasOnGround) {
                if (sideways) {
                    float impact = std::clamp(std::abs(m_prevVelX) * 0.0012f, 0.14f, 0.65f) * impactGain;
                    m_wStrainVelX -= impact * 18.f;
                } else {
                    float impact = std::clamp(std::abs(m_prevVelY) * 0.0012f, 0.14f, 0.65f) * impactGain;
                    m_wStrainVelY -= impact * 18.f;
                }
            } else if (!onGround && m_wasOnGround) {
                if (sideways) {
                    m_wStrainVelX += 4.8f * softScale * momentumSetting;
                } else {
                    m_wStrainVelY += 4.8f * softScale * momentumSetting;
                }
            }

            if (upsideDown != m_wasUpsideDown || sideways != m_wasSideways) {
                float flipImpulse = 4.6f * softScale * gravMultSetting * gravMod;
                if (sideways) {
                    m_wStrainVelX -= flipImpulse;
                } else {
                    m_wStrainVelY -= flipImpulse;
                }
                m_wInertiaVelX += std::clamp(-velX * 0.004f, -5.f, 5.f) * softScale * momentumSetting;
            }

            bool reversedX = (m_prevVelX * velX) < -2200.f;
            bool suddenStopX = std::abs(m_prevVelX) > 90.f && std::abs(velX) < 25.f;
            if (reversedX) {
                float dirImpulse = std::clamp((velX - m_prevVelX) * 0.010f, -14.f, 14.f) * softScale * momentumSetting;
                m_wInertiaVelX -= dirImpulse;
                m_wStrainVelX -= std::abs(dirImpulse) * 0.65f;
            } else if (suddenStopX) {
                float stopImpulse = std::clamp(m_prevVelX * 0.015f, -10.f, 10.f) * softScale * momentumSetting;
                m_wInertiaVelX += stopImpulse;
                m_wStrainVelX -= std::abs(stopImpulse) * 0.55f;
            }

            float gravSagMag = std::clamp(0.06f * gravMod * gravMultSetting * softScale * (onGround ? 1.25f : 0.45f) * vehScale, 0.f, 0.55f);
            float targetStrainX = sideways ? -gravSagMag : 0.f;
            float targetStrainY = sideways ? 0.f : -gravSagMag;

            float speedStretch = std::clamp((std::abs(velY) * 0.00028f - std::abs(velX) * 0.00008f) * velStretchSetting * softScale, -0.35f, 0.55f);
            targetStrainY += speedStretch;

            float targetInertiaX = std::clamp((-accelX * 0.00016f * momentumSetting - velX * 0.00028f * velStretchSetting) * softScale, -0.75f, 0.75f);
            float targetInertiaY = std::clamp((-accelY * 0.00017f * momentumSetting - velY * 0.00026f * velStretchSetting) * softScale, -0.75f, 0.75f);
            float targetAngWhip = std::clamp((-angAccel * 0.00005f - angVel * 0.00024f) * softScale * momentumSetting, -0.60f, 0.60f);

            float pRad = CC_DEGREES_TO_RADIANS(playerRotDeg);
            float mRad = CC_DEGREES_TO_RADIANS(mainRotDeg);
            float pSx = player->getScaleX() < 0.f ? -1.f : 1.f;
            float pSy = player->getScaleY() < 0.f ? -1.f : 1.f;

            float n00 = std::cos(mRad);
            float n01 = std::sin(mRad);
            float n10 = -n01;
            float n11 = n00;

            float cp = std::cos(pRad);
            float sp = std::sin(pRad);
            float p00 = pSx * cp;
            float p01 = pSy * sp;
            float p10 = -pSx * sp;
            float p11 = pSy * cp;

            float m00 = p00 * n00 + p01 * n10;
            float m01 = p00 * n01 + p01 * n11;
            float m10 = p10 * n00 + p11 * n10;
            float m11 = p10 * n01 + p11 * n11;
            float det = m00 * m11 - m01 * m10;

            int substeps = (intensity > 2.5f || elasticity > 2.0f) ? 6 : 4;
            float subDt = stepDt / static_cast<float>(substeps);

            float stiffnessFactor = 1.f / std::pow(intensity, 0.52f);
            float dampingFactor = dampingSetting / std::pow(elasticity, 0.72f);
            float modeStiffness = std::clamp(210.f * stiffnessFactor, 38.f, 420.f);
            float modeDamping = std::clamp(14.0f * dampingFactor, 2.2f, 38.f);
            float vertStiffness = std::clamp(290.f * std::pow(intensity, -0.45f), 55.f, 520.f);
            float vertDamping = std::clamp(17.5f * dampingFactor, 2.8f, 44.f);

            for (int s = 0; s < substeps; ++s) {
                m_wStrainVelX += ((targetStrainX - m_wStrainX) * modeStiffness - modeDamping * m_wStrainVelX) * subDt;
                m_wStrainX = std::clamp(m_wStrainX + m_wStrainVelX * subDt, -0.68f, 0.75f);

                m_wStrainVelY += ((targetStrainY - m_wStrainY) * modeStiffness - modeDamping * m_wStrainVelY) * subDt;
                m_wStrainY = std::clamp(m_wStrainY + m_wStrainVelY * subDt, -0.68f, 0.75f);

                m_wInertiaVelX += ((targetInertiaX - m_wInertiaX) * modeStiffness * 0.85f - modeDamping * m_wInertiaVelX) * subDt;
                m_wInertiaX = std::clamp(m_wInertiaX + m_wInertiaVelX * subDt, -0.78f, 0.78f);

                m_wInertiaVelY += ((targetInertiaY - m_wInertiaY) * modeStiffness * 0.85f - modeDamping * m_wInertiaVelY) * subDt;
                m_wInertiaY = std::clamp(m_wInertiaY + m_wInertiaVelY * subDt, -0.78f, 0.78f);

                m_angWhipVel += ((targetAngWhip - m_angWhip) * modeStiffness * 0.75f - modeDamping * m_angWhipVel) * subDt;
                m_angWhip = std::clamp(m_angWhip + m_angWhipVel * subDt, -0.65f, 0.65f);

                float worldScaleY = 1.f + m_wStrainY - m_wStrainX * 0.42f;
                float worldScaleX = (1.f + m_wStrainX) / std::sqrt(std::max(0.40f, 1.f + m_wStrainY));
                worldScaleX = std::clamp(worldScaleX, 0.44f, 1.85f);
                worldScaleY = std::clamp(worldScaleY, 0.44f, 1.85f);

                for (int j = 0; j < kGrid; ++j) {
                    float v = static_cast<float>(j) / static_cast<float>(kGrid - 1);
                    float yNorm = v * 2.f - 1.f;
                    for (int i = 0; i < kGrid; ++i) {
                        int idx = j * kGrid + i;
                        float u = static_cast<float>(i) / static_cast<float>(kGrid - 1);
                        float xNorm = u * 2.f - 1.f;

                        float rx = xNorm * kHalfSizePt;
                        float ry = yNorm * kHalfSizePt;

                        float wx = m00 * rx + m01 * ry;
                        float wy = m10 * rx + m11 * ry;

                        float wxNorm = wx / kHalfSizePt;
                        float wyNorm = wy / kHalfSizePt;

                        float bulgeX = 1.f + (worldScaleX - 1.f) * (0.65f + 0.35f * std::cos(wyNorm * kPi * 0.5f));
                        float bulgeY = 1.f + (worldScaleY - 1.f) * (0.65f + 0.35f * std::cos(wxNorm * kPi * 0.5f));

                        float gravFlare = sideways
                            ? (1.f + gravSagMag * 0.35f * (1.f - wxNorm * gravDir))
                            : (1.f + gravSagMag * 0.35f * (1.f - wyNorm * gravDir));

                        float defWx = wx * bulgeX * (sideways ? 1.f : gravFlare) + m_wInertiaX * (wyNorm * 16.f * gravDir) + m_wInertiaX * (std::abs(wxNorm) * 4.f);
                        float defWy = wy * bulgeY * (sideways ? gravFlare : 1.f) + m_wInertiaY * (wxNorm * 12.f) + m_wInertiaY * (std::abs(wyNorm) * 4.f);

                        float dwx = defWx - wx;
                        float dwy = defWy - wy;

                        float localDx = m00 * dwx + m10 * dwy;
                        float localDy = m01 * dwx + m11 * dwy;

                        float r2 = xNorm * xNorm + yNorm * yNorm;
                        localDx += -yNorm * m_angWhip * det * (5.5f + 4.5f * r2);
                        localDy += xNorm * m_angWhip * det * (5.5f + 4.5f * r2);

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
                                m_ox[idx] = std::clamp(prevOx[idx] * 0.70f + avgX * 0.30f, -kMaxOffsetPt, kMaxOffsetPt);
                                m_oy[idx] = std::clamp(prevOy[idx] * 0.70f + avgY * 0.30f, -kMaxOffsetPt, kMaxOffsetPt);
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

        void captureIcon(PlayerObject* player, bool& hidRobotOut, bool& hidSpiderOut) {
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

            auto* robotBatch = getDirectChildBatch(player, true);
            auto* spiderBatch = getDirectChildBatch(player, false);

            CCPoint rOrigPos{}, sOrigPos{};
            float rOrigRot = 0.f, sOrigRot = 0.f;
            float rOrigSX = 1.f, rOrigSY = 1.f, sOrigSX = 1.f, sOrigSY = 1.f;
            bool rWasVis = false, sWasVis = false;

            if (robotBatch && (robotBatch->isVisible() || hidRobotOut)) {
                rWasVis = true;
                hidRobotOut = true;
                rOrigPos = robotBatch->getPosition();
                rOrigRot = robotBatch->getRotation();
                rOrigSX = robotBatch->getScaleX();
                rOrigSY = robotBatch->getScaleY();
                robotBatch->setVisible(true);
                robotBatch->setPosition({ kHalfSizePt, kHalfSizePt });
                robotBatch->setRotation(0.f);
                robotBatch->setScaleX(rOrigSX < 0.f ? -1.f : 1.f);
                robotBatch->setScaleY(rOrigSY < 0.f ? -1.f : 1.f);
            }
            if (spiderBatch && (spiderBatch->isVisible() || hidSpiderOut)) {
                sWasVis = true;
                hidSpiderOut = true;
                sOrigPos = spiderBatch->getPosition();
                sOrigRot = spiderBatch->getRotation();
                sOrigSX = spiderBatch->getScaleX();
                sOrigSY = spiderBatch->getScaleY();
                spiderBatch->setVisible(true);
                spiderBatch->setPosition({ kHalfSizePt, kHalfSizePt });
                spiderBatch->setRotation(0.f);
                spiderBatch->setScaleX(sOrigSX < 0.f ? -1.f : 1.f);
                spiderBatch->setScaleY(sOrigSY < 0.f ? -1.f : 1.f);
            }

            mainLayer->setVisible(true);
            mainLayer->setPosition({ kHalfSizePt, kHalfSizePt });
            mainLayer->setRotation(0.f);
            mainLayer->setScaleX(origScaleX < 0.f ? -1.f : 1.f);
            mainLayer->setScaleY(origScaleY < 0.f ? -1.f : 1.f);
            mainLayer->setSkewX(0.f);
            mainLayer->setSkewY(0.f);

            m_rt->beginWithClear(0.f, 0.f, 0.f, 0.f);
            mainLayer->visit();
            if (rWasVis && robotBatch) robotBatch->visit();
            if (sWasVis && spiderBatch) spiderBatch->visit();
            m_rt->end();

            mainLayer->setPosition(origPos);
            mainLayer->setRotation(origRot);
            mainLayer->setScaleX(origScaleX);
            mainLayer->setScaleY(origScaleY);
            mainLayer->setSkewX(origSkewX);
            mainLayer->setSkewY(origSkewY);
            mainLayer->setVisible(false);

            if (rWasVis && robotBatch) {
                robotBatch->setPosition(rOrigPos);
                robotBatch->setRotation(rOrigRot);
                robotBatch->setScaleX(rOrigSX);
                robotBatch->setScaleY(rOrigSY);
                robotBatch->setVisible(false);
            }
            if (sWasVis && spiderBatch) {
                spiderBatch->setPosition(sOrigPos);
                spiderBatch->setRotation(sOrigRot);
                spiderBatch->setScaleX(sOrigSX);
                spiderBatch->setScaleY(sOrigSY);
                spiderBatch->setVisible(false);
            }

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
            ccGLBlendFunc(CC_BLEND_SRC, CC_BLEND_DST);
            CC_INCREMENT_GL_DRAWS(1);
        }
    };
}

class $modify(AVSSoftbodyPlayer, PlayerObject) {
    struct Fields {
        Ref<SoftbodyMeshNode> m_meshNode;
        bool m_hidRobotBatch = false;
        bool m_hidSpiderBatch = false;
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
        if (m_fields->m_hidRobotBatch) {
            if (auto* b = getDirectChildBatch(this, true)) b->setVisible(true);
            m_fields->m_hidRobotBatch = false;
        }
        if (m_fields->m_hidSpiderBatch) {
            if (auto* b = getDirectChildBatch(this, false)) b->setVisible(true);
            m_fields->m_hidSpiderBatch = false;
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
        mesh->captureIcon(this, m_fields->m_hidRobotBatch, m_fields->m_hidSpiderBatch);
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
    g_softbodyGravity.store(static_cast<float>(mod->getSettingValue<double>("softbody-gravity")));
    g_softbodyVelStretch.store(static_cast<float>(mod->getSettingValue<double>("softbody-velocity-stretch")));
    g_softbodyMomentum.store(static_cast<float>(mod->getSettingValue<double>("softbody-momentum")));
    g_softbodyDamping.store(static_cast<float>(mod->getSettingValue<double>("softbody-damping")));

    geode::listenForSettingChanges<bool>("softbody-icons", [](bool val) {
        g_softbodyEnabled.store(val);
    });
    geode::listenForSettingChanges<double>("softbody-intensity", [](double val) {
        g_softbodyIntensity.store(static_cast<float>(val));
    });
    geode::listenForSettingChanges<double>("softbody-elasticity", [](double val) {
        g_softbodyElasticity.store(static_cast<float>(val));
    });
    geode::listenForSettingChanges<double>("softbody-gravity", [](double val) {
        g_softbodyGravity.store(static_cast<float>(val));
    });
    geode::listenForSettingChanges<double>("softbody-velocity-stretch", [](double val) {
        g_softbodyVelStretch.store(static_cast<float>(val));
    });
    geode::listenForSettingChanges<double>("softbody-momentum", [](double val) {
        g_softbodyMomentum.store(static_cast<float>(val));
    });
    geode::listenForSettingChanges<double>("softbody-damping", [](double val) {
        g_softbodyDamping.store(static_cast<float>(val));
    });
}
