#include <Geode/Geode.hpp>
#include <Geode/modify/ShaderLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/CCParticleSystem.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>

using namespace geode::prelude;

namespace {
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
}

class $modify(AVSPerfShaderLayer, ShaderLayer) {
    void visit() {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        ShaderLayer::visit();

        if (measure) {
            PerfStats::get().frameShadMs += (nowSeconds() - t0) * 1000.0;
        }
    }
};

class $modify(AVSPerfBGL, GJBaseGameLayer) {
    void processMoveActionsStep(float dt, bool isLastStep) {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        GJBaseGameLayer::processMoveActionsStep(dt, isLastStep);

        if (measure) {
            PerfStats::get().frameTrigMs += (nowSeconds() - t0) * 1000.0;
        }
    }
};

class $modify(AVSPerfPlayLayer, PlayLayer) {
    struct Fields {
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
};

class $modify(AVSPerfParticleSystem, CCParticleSystem) {
    void update(float dt) {
        bool measure = g_perfMonitor.load();
        double t0 = measure ? nowSeconds() : 0.0;

        CCParticleSystem::update(dt);

        if (measure) {
            PerfStats::get().framePartMs += (nowSeconds() - t0) * 1000.0;
        }
    }
};

$on_mod(Loaded) {
    auto* mod = Mod::get();
    mod->setSavedValue("optimizations-available", false);
    mod->setSettingValue("optimize-shaders", false);
    mod->setSettingValue("shader-downscale", false);
    mod->setSettingValue("optimize-objects", false);
    mod->setSettingValue("optimize-triggers", false);
    mod->setSettingValue("reduce-object-glow", false);
    mod->setSettingValue("force-ldm-objects", false);

    g_perfMonitor.store(mod->getSettingValue<bool>("perf-monitor"));

    geode::listenForSettingChanges<bool>("perf-monitor", [](bool val) {
        g_perfMonitor.store(val);
    });
}
