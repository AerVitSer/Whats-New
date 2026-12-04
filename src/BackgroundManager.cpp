#include "BackgroundManager.hpp"

#include <Geode/ui/LazySprite.hpp>
#include <Geode/modify/MenuGameLayer.hpp>
#include <Geode/modify/CreatorLayer.hpp>
#include <Geode/modify/LevelSelectLayer.hpp>
#include <Geode/modify/LevelSearchLayer.hpp>
#include <Geode/modify/LevelBrowserLayer.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/EditLevelLayer.hpp>
#include <Geode/modify/LevelListLayer.hpp>
#include <Geode/modify/GJGarageLayer.hpp>
#include <Geode/modify/GauntletSelectLayer.hpp>
#include <Geode/modify/GauntletLayer.hpp>
#include <Geode/modify/LeaderboardsLayer.hpp>
#include <Geode/modify/SecretRewardsLayer.hpp>
#include <Geode/modify/LevelAreaLayer.hpp>
#include <Geode/modify/LevelAreaInnerLayer.hpp>
#include <Geode/modify/SecretLayer.hpp>
#include <Geode/modify/SecretLayer2.hpp>
#include <Geode/modify/SecretLayer3.hpp>
#include <Geode/modify/SecretLayer4.hpp>
#include <Geode/utils/NodeIDs.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <random>

using namespace geode::prelude;

namespace avsqol {

namespace {
    constexpr auto kCustomBgNodeId = "avs-custom-menu-bg"_spr;
    constexpr auto kMainMenuHideFlag = "avs-main-menu-bg-active"_spr;

    bool pathExists(asp::fs::Path const& p) {
        std::error_code ec;
        return std::filesystem::exists(std::filesystem::path(p.string()), ec);
    }

    uint64_t fnv1a64(std::vector<uint8_t> const& data) {
        uint64_t h = 14695981039346656037ULL;
        for (uint8_t b : data) {
            h ^= static_cast<uint64_t>(b);
            h *= 1099511628211ULL;
        }
        return h;
    }

    bool computeFileSignature(asp::fs::Path const& path, uint64_t& outSize, uint64_t& outHash) {
        auto res = file::readBinary(path);
        if (!res) return false;
        auto bytes = res.unwrap();
        outSize = static_cast<uint64_t>(bytes.size());
        outHash = fnv1a64(bytes);
        return outSize > 0;
    }

    void fitSpriteToCoverSize(CCSprite* spr, CCSize targetSize) {
        if (!spr) return;
        auto sz = spr->getContentSize();
        if (sz.width <= 1.f || sz.height <= 1.f) return;
        float sx = targetSize.width / sz.width;
        float sy = targetSize.height / sz.height;
        spr->setAnchorPoint({ 0.5f, 0.5f });
        spr->setScale(std::max(sx, sy));
        spr->setPosition(targetSize * 0.5f);
    }

    CCSprite* findBackgroundSprite(CCNode* layer) {
        if (!layer) return nullptr;
        if (auto* byId = typeinfo_cast<CCSprite*>(layer->getChildByID("background"))) {
            if (!typeinfo_cast<CCScale9Sprite*>(byId)) {
                return byId;
            }
        }

        auto winSize = CCDirector::get()->getWinSize();
        for (auto* child : CCArrayExt<CCNode*>(layer->getChildren())) {
            if (child->getID() == kCustomBgNodeId) continue;
            auto* spr = typeinfo_cast<CCSprite*>(child);
            if (!spr || typeinfo_cast<CCScale9Sprite*>(spr)) continue;
            auto scaled = spr->getScaledContentSize();
            if (scaled.width >= winSize.width * 0.7f && scaled.height >= winSize.height * 0.7f) {
                return spr;
            }
        }
        return nullptr;
    }

    CCSize getTargetCropPixelSize() {
        auto winSize = CCDirector::get()->getWinSize();
        float aspect = (winSize.height > 1.f) ? (winSize.width / winSize.height) : (16.f / 9.f);
        auto frameSize = CCEGLView::sharedOpenGLView()->getFrameSize();

        float w = frameSize.width > 64.f ? frameSize.width : 1920.f;
        float h = frameSize.height > 64.f ? frameSize.height : (w / aspect);

        if (w > 1920.f) {
            float k = 1920.f / w;
            w *= k;
            h *= k;
        }
        if (h > 1080.f) {
            float k = 1080.f / h;
            w *= k;
            h *= k;
        }

        h = std::max(64.f, std::round(h));
        w = std::max(64.f, std::round(h * aspect));
        return { w, h };
    }

    bool renderSpriteToPngFile(
        CCSprite* src,
        int outW,
        int outH,
        CCPoint centerPos,
        float scaleX,
        float scaleY,
        float rotationDeg,
        asp::fs::Path const& outPath
    ) {
        if (!src || outW <= 0 || outH <= 0) return false;
        auto* tex = src->getTexture();
        if (!tex) return false;

        ccTexParams linearParams{ GL_LINEAR, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE };
        tex->setTexParameters(&linearParams);

        auto* tempSpr = CCSprite::createWithTexture(tex);
        if (!tempSpr) return false;
        tempSpr->setAnchorPoint({ 0.5f, 0.5f });
        tempSpr->setPosition(centerPos);
        tempSpr->setScaleX(scaleX);
        tempSpr->setScaleY(scaleY);
        tempSpr->setRotation(rotationDeg);
        tempSpr->setColor({ 255, 255, 255 });
        tempSpr->setOpacity(255);

        auto* director = CCDirector::sharedDirector();
        float prevScaleFactor = director->getContentScaleFactor();
        director->setContentScaleFactor(1.0f);
        auto* rt = CCRenderTexture::create(outW, outH, kCCTexture2DPixelFormat_RGBA8888);
        director->setContentScaleFactor(prevScaleFactor);
        if (!rt) return false;

        rt->beginWithClear(0.f, 0.f, 0.f, 1.f);
        glViewport(0, 0, outW, outH);
        kmGLMatrixMode(KM_GL_PROJECTION);
        kmGLLoadIdentity();
        kmMat4 orthoMatrix;
        kmMat4OrthographicProjection(
            &orthoMatrix,
            0.f,
            static_cast<float>(outW),
            0.f,
            static_cast<float>(outH),
            -1024.f,
            1024.f
        );
        kmGLMultMatrix(&orthoMatrix);
        kmGLMatrixMode(KM_GL_MODELVIEW);
        kmGLLoadIdentity();
        tempSpr->visit();
        rt->end();

        director->setProjection(director->getProjection());

        auto* img = rt->newCCImage(true);
        if (!img) return false;

        auto pathStr = outPath.string();
        bool ok = img->saveToFile(pathStr.c_str(), false);
        CC_SAFE_DELETE(img);
        return ok;
    }

    void setMainMenuExtrasVisible(MenuGameLayer* layer, bool visible) {
        if (!layer) return;

        if (auto* ground = layer->getChildByID("ground")) {
            ground->setVisible(visible);
        } else if (layer->m_groundLayer) {
            layer->m_groundLayer->setVisible(visible);
        }

        if (layer->m_backgroundSprite) {
            layer->m_backgroundSprite->setVisible(visible);
        }

        if (layer->m_playerObject) {
            layer->m_playerObject->setVisible(visible);
        }
        if (auto* streak = layer->getChildByID("player-streak")) {
            streak->setVisible(visible);
        }
        if (auto* wave = layer->getChildByID("player-wave-trail")) {
            wave->setVisible(visible);
        }

        auto winSize = CCDirector::get()->getWinSize();
        for (auto* child : CCArrayExt<CCNode*>(layer->getChildren())) {
            if (child->getID() == kCustomBgNodeId) continue;
            if (typeinfo_cast<CCParticleSystemQuad*>(child) || typeinfo_cast<PlayerObject*>(child)) {
                child->setVisible(visible);
            } else if (auto* spr = typeinfo_cast<CCSprite*>(child)) {
                if (!typeinfo_cast<CCScale9Sprite*>(spr)) {
                    auto scaled = spr->getScaledContentSize();
                    if (scaled.width >= winSize.width * 0.5f && scaled.height >= winSize.height * 0.5f) {
                        spr->setVisible(visible);
                    }
                }
            }
        }
    }
}

BackgroundManager& BackgroundManager::get() {
    static BackgroundManager instance;
    return instance;
}

std::vector<BgSpotDef> const& BackgroundManager::spotDefinitions() {
    static const std::vector<BgSpotDef> kSpots = {
        { "main-menu", "Main Menu" },
        { "creator-layer", "Creator Menu" },
        { "level-select", "Main Levels" },
        { "level-search", "Search Levels" },
        { "level-browser", "Level Browser" },
        { "level-info", "Level Info" },
        { "edit-level", "Edit Level" },
        { "level-lists", "Level Lists" },
        { "garage", "Icon Kit / Garage" },
        { "gauntlets", "Gauntlets" },
        { "leaderboards", "Leaderboards" },
        { "treasure-room", "Treasure Room" },
        { "tower", "The Tower" },
        { "vaults", "Vaults & Basement" }
    };
    return kSpots;
}

asp::fs::Path BackgroundManager::baseDir() const {
    return Mod::get()->getSaveDir() / "backgrounds";
}

asp::fs::Path BackgroundManager::uncroppedDir() const {
    return baseDir() / "uncropped";
}

asp::fs::Path BackgroundManager::croppedDir() const {
    return baseDir() / "cropped";
}

asp::fs::Path BackgroundManager::thumbsDir() const {
    return baseDir() / "thumbs";
}

asp::fs::Path BackgroundManager::uncroppedImagePath(UncroppedBg const& item) const {
    return uncroppedDir() / item.fileName;
}

asp::fs::Path BackgroundManager::uncroppedThumbPath(UncroppedBg const& item) const {
    return thumbsDir() / item.thumbName;
}

asp::fs::Path BackgroundManager::croppedImagePath(CroppedBg const& item) const {
    return croppedDir() / item.fileName;
}

asp::fs::Path BackgroundManager::croppedThumbPath(CroppedBg const& item) const {
    return thumbsDir() / item.thumbName;
}

void BackgroundManager::ensureLoaded() {
    if (m_loaded) return;
    m_loaded = true;

    (void)file::createDirectoryAll(uncroppedDir());
    (void)file::createDirectoryAll(croppedDir());
    (void)file::createDirectoryAll(thumbsDir());

    auto cfgPath = baseDir() / "config.json";
    auto res = file::readJson(cfgPath);
    if (!res) return;

    auto root = res.unwrap();
    m_activeCroppedId = root["activeCroppedId"].as<std::string>().unwrapOr("");
    m_itemsPerPage = std::clamp(root["itemsPerPage"].as<int>().unwrapOr(12), 10, 25);

    m_uncropped.clear();
    if (auto arrRes = root["uncropped"].as<std::vector<matjson::Value>>()) {
        for (auto const& v : arrRes.unwrap()) {
            UncroppedBg u;
            u.id = v["id"].as<std::string>().unwrapOr("");
            u.name = v["name"].as<std::string>().unwrapOr("Background");
            u.fileName = v["fileName"].as<std::string>().unwrapOr("");
            u.thumbName = v["thumbName"].as<std::string>().unwrapOr("");
            u.fileSize = v["fileSize"].as<uint64_t>().unwrapOr(0);
            u.contentHash = v["contentHash"].as<uint64_t>().unwrapOr(0);
            u.width = v["width"].as<int>().unwrapOr(0);
            u.height = v["height"].as<int>().unwrapOr(0);
            if (!u.id.empty() && !u.fileName.empty() && pathExists(uncroppedImagePath(u))) {
                m_uncropped.push_back(std::move(u));
            }
        }
    }

    m_cropped.clear();
    if (auto arrRes = root["cropped"].as<std::vector<matjson::Value>>()) {
        for (auto const& v : arrRes.unwrap()) {
            CroppedBg c;
            c.id = v["id"].as<std::string>().unwrapOr("");
            c.name = v["name"].as<std::string>().unwrapOr("Cropped BG");
            c.fileName = v["fileName"].as<std::string>().unwrapOr("");
            c.thumbName = v["thumbName"].as<std::string>().unwrapOr("");
            c.sourceId = v["sourceId"].as<std::string>().unwrapOr("");
            c.fileSize = v["fileSize"].as<uint64_t>().unwrapOr(0);
            c.contentHash = v["contentHash"].as<uint64_t>().unwrapOr(0);
            c.width = v["width"].as<int>().unwrapOr(0);
            c.height = v["height"].as<int>().unwrapOr(0);
            if (!c.id.empty() && !c.fileName.empty() && pathExists(croppedImagePath(c))) {
                m_cropped.push_back(std::move(c));
            }
        }
    }

    if (!m_activeCroppedId.empty() && !findCropped(m_activeCroppedId)) {
        m_activeCroppedId.clear();
    }

    m_spots.clear();
    if (auto mapRes = root["spots"].as<std::map<std::string, matjson::Value>>()) {
        for (auto const& [spotKey, spotVal] : mapRes.unwrap()) {
            SpotPoolConfig pool;
            if (auto entRes = spotVal["entries"].as<std::vector<matjson::Value>>()) {
                for (auto const& ev : entRes.unwrap()) {
                    SpotBgEntry e;
                    e.croppedId = ev["croppedId"].as<std::string>().unwrapOr("");
                    e.weight = std::clamp(ev["weight"].as<double>().unwrapOr(100.0), 0.01, 10000.0);
                    e.colorR = static_cast<uint8_t>(std::clamp(ev["r"].as<int>().unwrapOr(255), 0, 255));
                    e.colorG = static_cast<uint8_t>(std::clamp(ev["g"].as<int>().unwrapOr(255), 0, 255));
                    e.colorB = static_cast<uint8_t>(std::clamp(ev["b"].as<int>().unwrapOr(255), 0, 255));
                    if (!e.croppedId.empty() && findCropped(e.croppedId)) {
                        pool.entries.push_back(std::move(e));
                    }
                }
            }
            if (!pool.entries.empty()) {
                m_spots[spotKey] = std::move(pool);
            }
        }
    }
}

void BackgroundManager::saveConfig() {
    ensureLoaded();
    (void)file::createDirectoryAll(baseDir());

    std::vector<matjson::Value> uncroppedArr;
    for (auto const& u : m_uncropped) {
        std::map<std::string, matjson::Value> obj;
        obj["id"] = u.id;
        obj["name"] = u.name;
        obj["fileName"] = u.fileName;
        obj["thumbName"] = u.thumbName;
        obj["fileSize"] = u.fileSize;
        obj["contentHash"] = u.contentHash;
        obj["width"] = u.width;
        obj["height"] = u.height;
        uncroppedArr.push_back(matjson::Value(obj));
    }

    std::vector<matjson::Value> croppedArr;
    for (auto const& c : m_cropped) {
        std::map<std::string, matjson::Value> obj;
        obj["id"] = c.id;
        obj["name"] = c.name;
        obj["fileName"] = c.fileName;
        obj["thumbName"] = c.thumbName;
        obj["sourceId"] = c.sourceId;
        obj["fileSize"] = c.fileSize;
        obj["contentHash"] = c.contentHash;
        obj["width"] = c.width;
        obj["height"] = c.height;
        croppedArr.push_back(matjson::Value(obj));
    }

    std::map<std::string, matjson::Value> spotsMap;
    for (auto const& [k, pool] : m_spots) {
        if (pool.entries.empty()) continue;
        std::vector<matjson::Value> entriesArr;
        for (auto const& e : pool.entries) {
            std::map<std::string, matjson::Value> eo;
            eo["croppedId"] = e.croppedId;
            eo["weight"] = e.weight;
            eo["r"] = static_cast<int>(e.colorR);
            eo["g"] = static_cast<int>(e.colorG);
            eo["b"] = static_cast<int>(e.colorB);
            entriesArr.push_back(matjson::Value(eo));
        }
        std::map<std::string, matjson::Value> spotObj;
        spotObj["entries"] = entriesArr;
        spotsMap[k] = matjson::Value(spotObj);
    }

    std::map<std::string, matjson::Value> root;
    root["activeCroppedId"] = m_activeCroppedId;
    root["itemsPerPage"] = m_itemsPerPage;
    root["uncropped"] = uncroppedArr;
    root["cropped"] = croppedArr;
    root["spots"] = spotsMap;

    (void)file::writeStringSafe(baseDir() / "config.json", matjson::Value(root).dump());
}

std::vector<UncroppedBg> const& BackgroundManager::uncroppedList() const {
    return m_uncropped;
}

std::vector<CroppedBg> const& BackgroundManager::croppedList() const {
    return m_cropped;
}

std::string const& BackgroundManager::activeCroppedId() const {
    return m_activeCroppedId;
}

int BackgroundManager::itemsPerPage() const {
    return m_itemsPerPage;
}

void BackgroundManager::setItemsPerPage(int count) {
    ensureLoaded();
    m_itemsPerPage = std::clamp(count, 10, 25);
    saveConfig();
}

UncroppedBg const* BackgroundManager::findUncropped(std::string const& id) const {
    for (auto const& u : m_uncropped) {
        if (u.id == id) return &u;
    }
    return nullptr;
}

CroppedBg const* BackgroundManager::findCropped(std::string const& id) const {
    for (auto const& c : m_cropped) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

void BackgroundManager::setActiveCroppedId(std::string const& id) {
    ensureLoaded();
    if (id.empty()) {
        m_activeCroppedId.clear();
    } else if (findCropped(id)) {
        m_activeCroppedId = id;
    }
    saveConfig();
}

bool BackgroundManager::renameUncropped(std::string const& id, std::string const& newName) {
    ensureLoaded();
    if (newName.empty()) return false;
    for (auto& u : m_uncropped) {
        if (u.id == id) {
            u.name = newName;
            saveConfig();
            return true;
        }
    }
    return false;
}

bool BackgroundManager::renameCropped(std::string const& id, std::string const& newName) {
    ensureLoaded();
    if (newName.empty()) return false;
    for (auto& c : m_cropped) {
        if (c.id == id) {
            c.name = newName;
            saveConfig();
            return true;
        }
    }
    return false;
}

bool BackgroundManager::deleteUncropped(std::string const& id) {
    ensureLoaded();
    for (auto it = m_uncropped.begin(); it != m_uncropped.end(); ++it) {
        if (it->id == id) {
            auto imgP = uncroppedImagePath(*it);
            auto thmP = uncroppedThumbPath(*it);
            removeCachedTexture(imgP);
            removeCachedTexture(thmP);
            std::error_code ec;
            std::filesystem::remove(std::filesystem::path(imgP.string()), ec);
            std::filesystem::remove(std::filesystem::path(thmP.string()), ec);
            m_uncropped.erase(it);
            for (auto& c : m_cropped) {
                if (c.sourceId == id) c.sourceId.clear();
            }
            saveConfig();
            return true;
        }
    }
    return false;
}

bool BackgroundManager::deleteCropped(std::string const& id) {
    ensureLoaded();
    for (auto it = m_cropped.begin(); it != m_cropped.end(); ++it) {
        if (it->id == id) {
            auto imgP = croppedImagePath(*it);
            auto thmP = croppedThumbPath(*it);
            removeCachedTexture(imgP);
            removeCachedTexture(thmP);
            std::error_code ec;
            std::filesystem::remove(std::filesystem::path(imgP.string()), ec);
            std::filesystem::remove(std::filesystem::path(thmP.string()), ec);
            m_cropped.erase(it);
            if (m_activeCroppedId == id) {
                m_activeCroppedId.clear();
            }
            for (auto spotIt = m_spots.begin(); spotIt != m_spots.end();) {
                auto& entries = spotIt->second.entries;
                entries.erase(
                    std::remove_if(entries.begin(), entries.end(), [&](SpotBgEntry const& e) {
                        return e.croppedId == id;
                    }),
                    entries.end()
                );
                if (entries.empty()) {
                    spotIt = m_spots.erase(spotIt);
                } else {
                    if (entries.size() == 1) entries[0].weight = 100.0;
                    ++spotIt;
                }
            }
            saveConfig();
            return true;
        }
    }
    return false;
}

std::string BackgroundManager::generateUniqueId(std::string const& prefix) const {
    auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
    static uint32_t s_counter = 0;
    return fmt::format("{}_{}_{}", prefix, nowMs, ++s_counter);
}

void BackgroundManager::removeCachedTexture(asp::fs::Path const& p) const {
    auto pathStr = p.string();
    if (pathStr.empty()) return;
    if (auto* tc = CCTextureCache::sharedTextureCache()) {
        tc->removeTextureForKey(pathStr.c_str());
    }
}

bool BackgroundManager::buildThumbnailFile(asp::fs::Path const& srcImagePath, asp::fs::Path const& dstThumbPath) {
    auto srcStr = srcImagePath.string();
    auto* spr = CCSprite::create(srcStr.c_str());
    if (!spr || !spr->getTexture()) return false;

    constexpr int kThumbW = 160;
    constexpr int kThumbH = 90;
    auto sz = spr->getContentSize();
    if (sz.width <= 1.f || sz.height <= 1.f) return false;

    float scale = std::max(static_cast<float>(kThumbW) / sz.width, static_cast<float>(kThumbH) / sz.height);
    bool ok = renderSpriteToPngFile(
        spr,
        kThumbW,
        kThumbH,
        { kThumbW * 0.5f, kThumbH * 0.5f },
        scale,
        scale,
        0.f,
        dstThumbPath
    );
    removeCachedTexture(srcImagePath);
    removeCachedTexture(dstThumbPath);
    return ok;
}

BackgroundManager::ImportResult BackgroundManager::importUncroppedFile(asp::fs::Path const& srcPath) {
    ensureLoaded();
    ImportResult res;

    if (!pathExists(srcPath)) {
        res.message = "Selected file does not exist.";
        return res;
    }

    uint64_t fSize = 0;
    uint64_t fHash = 0;
    if (!computeFileSignature(srcPath, fSize, fHash)) {
        res.message = "Could not read image file.";
        return res;
    }

    for (auto const& u : m_uncropped) {
        if (u.fileSize == fSize && u.contentHash == fHash && pathExists(uncroppedImagePath(u))) {
            res.ok = true;
            res.alreadyExisted = true;
            res.existingId = u.id;
            res.message = fmt::format("Reused existing uncropped image '{}'.", u.name);
            return res;
        }
    }

    for (auto const& c : m_cropped) {
        if (c.fileSize == fSize && c.contentHash == fHash && pathExists(croppedImagePath(c))) {
            res.ok = true;
            res.alreadyExisted = true;
            res.wasCroppedDuplicate = true;
            res.existingId = c.id;
            res.message = fmt::format("Image already exists in Cropped as '{}'.", c.name);
            return res;
        }
    }

    auto srcStr = srcPath.string();
    auto* testImg = new CCImage();
    bool imgOk = testImg->initWithImageFile(srcStr.c_str());
    int imgW = imgOk ? testImg->getWidth() : 0;
    int imgH = imgOk ? testImg->getHeight() : 0;
    CC_SAFE_DELETE(testImg);

    if (!imgOk || imgW <= 0 || imgH <= 0) {
        res.message = "Unsupported or invalid image format.";
        return res;
    }

    std::filesystem::path stdSrc(srcStr);
    std::string id = generateUniqueId("uncrop");
    std::string ext = stdSrc.extension().string();
    if (ext.empty()) ext = ".png";
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });

    std::string fileName = id + ext;
    std::string thumbName = id + "_thumb.png";
    auto dstPath = uncroppedDir() / fileName;
    auto thumbPath = thumbsDir() / thumbName;

    std::error_code ec;
    std::filesystem::copy_file(
        stdSrc,
        std::filesystem::path(dstPath.string()),
        std::filesystem::copy_options::overwrite_existing,
        ec
    );
    if (ec) {
        res.message = "Failed to copy image into storage.";
        return res;
    }

    (void)buildThumbnailFile(dstPath, thumbPath);

    UncroppedBg entry;
    entry.id = id;
    entry.name = stdSrc.stem().string();
    if (entry.name.empty()) entry.name = "Background";
    entry.fileName = fileName;
    entry.thumbName = thumbName;
    entry.fileSize = fSize;
    entry.contentHash = fHash;
    entry.width = imgW;
    entry.height = imgH;

    m_uncropped.push_back(entry);
    saveConfig();

    res.ok = true;
    res.existingId = id;
    res.message = fmt::format("Imported '{}'.", entry.name);
    return res;
}

bool BackgroundManager::saveCroppedFromRender(
    std::string const& existingCropId,
    std::string const& sourceUncroppedId,
    std::string const& name,
    CCSprite* sourceSprite,
    CCSize previewFrameSize,
    CCPoint panOffset,
    float scaleInPreview,
    float rotationDeg
) {
    ensureLoaded();
    if (!sourceSprite || previewFrameSize.width <= 1.f || previewFrameSize.height <= 1.f) return false;

    CCSize targetPx = getTargetCropPixelSize();
    int outW = static_cast<int>(targetPx.width);
    int outH = static_cast<int>(targetPx.height);

    float ratioX = static_cast<float>(outW) / previewFrameSize.width;
    float ratioY = static_cast<float>(outH) / previewFrameSize.height;
    float scaleRatio = (ratioX + ratioY) * 0.5f;

    std::string cropId = existingCropId.empty() ? generateUniqueId("crop") : existingCropId;
    std::string fileName = cropId + ".png";
    std::string thumbName = cropId + "_thumb.png";
    auto cropPath = croppedDir() / fileName;
    auto thumbPath = thumbsDir() / thumbName;

    removeCachedTexture(cropPath);
    removeCachedTexture(thumbPath);

    CCPoint cropCenter{
        outW * 0.5f + panOffset.x * ratioX,
        outH * 0.5f + panOffset.y * ratioY
    };

    bool ok = renderSpriteToPngFile(
        sourceSprite,
        outW,
        outH,
        cropCenter,
        scaleInPreview * scaleRatio,
        scaleInPreview * scaleRatio,
        rotationDeg,
        cropPath
    );
    if (!ok) return false;

    constexpr int kThumbW = 160;
    constexpr int kThumbH = 90;
    float tRatioX = static_cast<float>(kThumbW) / previewFrameSize.width;
    float tRatioY = static_cast<float>(kThumbH) / previewFrameSize.height;
    float tScaleRatio = std::max(tRatioX, tRatioY);
    CCPoint thumbCenter{
        kThumbW * 0.5f + panOffset.x * tRatioX,
        kThumbH * 0.5f + panOffset.y * tRatioY
    };
    (void)renderSpriteToPngFile(
        sourceSprite,
        kThumbW,
        kThumbH,
        thumbCenter,
        scaleInPreview * tScaleRatio,
        scaleInPreview * tScaleRatio,
        rotationDeg,
        thumbPath
    );

    removeCachedTexture(cropPath);
    removeCachedTexture(thumbPath);

    uint64_t fSize = 0;
    uint64_t fHash = 0;
    (void)computeFileSignature(cropPath, fSize, fHash);

    std::string cleanName = name.empty() ? "Cropped Background" : name;

    for (auto& existing : m_cropped) {
        if (existing.id == cropId) {
            existing.name = cleanName;
            existing.fileName = fileName;
            existing.thumbName = thumbName;
            existing.sourceId = sourceUncroppedId;
            existing.fileSize = fSize;
            existing.contentHash = fHash;
            existing.width = outW;
            existing.height = outH;
            saveConfig();
            return true;
        }
    }

    CroppedBg c;
    c.id = cropId;
    c.name = cleanName;
    c.fileName = fileName;
    c.thumbName = thumbName;
    c.sourceId = sourceUncroppedId;
    c.fileSize = fSize;
    c.contentHash = fHash;
    c.width = outW;
    c.height = outH;
    m_cropped.push_back(std::move(c));
    saveConfig();
    return true;
}

SpotPoolConfig BackgroundManager::getSpotConfig(std::string const& spotKey) const {
    auto it = m_spots.find(spotKey);
    if (it != m_spots.end()) return it->second;
    return {};
}

void BackgroundManager::setSpotConfig(std::string const& spotKey, SpotPoolConfig const& cfg) {
    ensureLoaded();
    if (cfg.entries.empty()) {
        m_spots.erase(spotKey);
    } else {
        SpotPoolConfig cleaned = cfg;
        if (cleaned.entries.size() == 1) {
            cleaned.entries[0].weight = 100.0;
        }
        m_spots[spotKey] = std::move(cleaned);
    }
    saveConfig();
}

void BackgroundManager::clearSpotConfig(std::string const& spotKey) {
    ensureLoaded();
    m_spots.erase(spotKey);
    saveConfig();
}

bool BackgroundManager::hasCustomSpot(std::string const& spotKey) const {
    auto it = m_spots.find(spotKey);
    return it != m_spots.end() && !it->second.entries.empty();
}

ResolvedBackground BackgroundManager::resolveForSpot(std::string const& spotKey) {
    ensureLoaded();
    ResolvedBackground out;

    if (!Mod::get()->getSettingValue<bool>("custom-menu-backgrounds")) {
        return out;
    }

    auto it = m_spots.find(spotKey);
    if (it != m_spots.end() && !it->second.entries.empty()) {
        auto const& entries = it->second.entries;
        SpotBgEntry const* chosen = &entries[0];

        if (entries.size() > 1) {
            double totalWeight = 0.0;
            for (auto const& e : entries) {
                totalWeight += std::max(0.0, e.weight);
            }
            if (totalWeight > 0.0) {
                static thread_local std::mt19937_64 rng{ std::random_device{}() };
                std::uniform_real_distribution<double> dist(0.0, totalWeight);
                double roll = dist(rng);
                double accum = 0.0;
                for (auto const& e : entries) {
                    accum += std::max(0.0, e.weight);
                    if (roll <= accum) {
                        chosen = &e;
                        break;
                    }
                }
            }
        }

        if (auto const* crop = findCropped(chosen->croppedId)) {
            auto p = croppedImagePath(*crop);
            if (pathExists(p)) {
                out.active = true;
                out.imagePath = p;
                out.tint = { chosen->colorR, chosen->colorG, chosen->colorB };
                return out;
            }
        }
    }

    if (!m_activeCroppedId.empty()) {
        if (auto const* crop = findCropped(m_activeCroppedId)) {
            auto p = croppedImagePath(*crop);
            if (pathExists(p)) {
                out.active = true;
                out.imagePath = p;
                out.tint = { 255, 255, 255 };
                return out;
            }
        }
    }

    return out;
}

void BackgroundManager::applyToLayer(CCNode* layer, std::string const& spotKey) {
    if (!layer) return;

    auto* origBg = findBackgroundSprite(layer);
    if (auto* oldCustom = layer->getChildByID(kCustomBgNodeId)) {
        oldCustom->removeFromParent();
    }

    auto resolved = resolveForSpot(spotKey);
    if (!resolved.active) {
        if (origBg) origBg->setVisible(true);
        return;
    }

    auto targetSize = layer->getContentSize();
    if (targetSize.width <= 1.f || targetSize.height <= 1.f) {
        targetSize = CCDirector::get()->getWinSize();
    }

    int z = -10;
    if (origBg) {
        z = origBg->getZOrder();
        origBg->setVisible(false);
    }

    auto* lazy = LazySprite::create(targetSize, false);
    lazy->setID(kCustomBgNodeId);
    lazy->setAnchorPoint({ 0.5f, 0.5f });
    lazy->setPosition(targetSize * 0.5f);
    lazy->setColor(resolved.tint);
    ccColor3B tint = resolved.tint;
    lazy->setLoadCallback([weakLazy = WeakRef(lazy), targetSize, tint](Result<> res) {
        auto spr = weakLazy.lock();
        if (!spr) return;
        if (!res) {
            spr->setVisible(false);
            return;
        }
        spr->setColor(tint);
        fitSpriteToCoverSize(spr.data(), targetSize);
    });
    layer->addChild(lazy, z);
    lazy->loadFromFile(resolved.imagePath);
}

void BackgroundManager::applyToMainMenuGameLayer(MenuGameLayer* layer) {
    if (!layer) return;

    if (auto* oldCustom = layer->getChildByID(kCustomBgNodeId)) {
        oldCustom->removeFromParent();
    }

    auto* origBg = findBackgroundSprite(layer);
    auto resolved = resolveForSpot("main-menu");
    if (!resolved.active) {
        layer->setUserObject(kMainMenuHideFlag, nullptr);
        if (origBg) origBg->setVisible(true);
        setMainMenuExtrasVisible(layer, true);
        layer->setTouchEnabled(true);
        return;
    }

    layer->setUserObject(kMainMenuHideFlag, CCBool::create(true));
    setMainMenuExtrasVisible(layer, false);
    layer->setTouchEnabled(false);

    auto targetSize = layer->getContentSize();
    if (targetSize.width <= 1.f || targetSize.height <= 1.f) {
        targetSize = CCDirector::get()->getWinSize();
    }

    int z = origBg ? origBg->getZOrder() : -10;
    if (origBg) origBg->setVisible(false);

    auto* lazy = LazySprite::create(targetSize, false);
    lazy->setID(kCustomBgNodeId);
    lazy->setAnchorPoint({ 0.5f, 0.5f });
    lazy->setPosition(targetSize * 0.5f);
    lazy->setColor(resolved.tint);
    ccColor3B tint = resolved.tint;
    lazy->setLoadCallback([weakLazy = WeakRef(lazy), targetSize, tint](Result<> res) {
        auto spr = weakLazy.lock();
        if (!spr) return;
        if (!res) {
            spr->setVisible(false);
            return;
        }
        spr->setColor(tint);
        fitSpriteToCoverSize(spr.data(), targetSize);
    });
    layer->addChild(lazy, z);
    lazy->loadFromFile(resolved.imagePath);
}

void BackgroundManager::refreshOpenScenes() {
    auto* scene = CCDirector::sharedDirector()->getRunningScene();
    if (!scene) return;

    for (auto* child : CCArrayExt<CCNode*>(scene->getChildren())) {
        if (auto* garage = typeinfo_cast<GJGarageLayer*>(child)) {
            applyToLayer(garage, "garage");
        } else if (auto* mgl = typeinfo_cast<MenuGameLayer*>(child)) {
            applyToMainMenuGameLayer(mgl);
        } else if (auto* menu = typeinfo_cast<MenuLayer*>(child)) {
            if (auto* mgl = menu->getChildByType<MenuGameLayer>(0)) {
                applyToMainMenuGameLayer(mgl);
            }
        } else if (auto* creator = typeinfo_cast<CreatorLayer*>(child)) {
            applyToLayer(creator, "creator-layer");
        } else if (auto* lsl = typeinfo_cast<LevelSelectLayer*>(child)) {
            applyToLayer(lsl, "level-select");
        } else if (auto* search = typeinfo_cast<LevelSearchLayer*>(child)) {
            applyToLayer(search, "level-search");
        } else if (auto* browser = typeinfo_cast<LevelBrowserLayer*>(child)) {
            if (!browser->m_isOverlay) applyToLayer(browser, "level-browser");
        } else if (auto* info = typeinfo_cast<LevelInfoLayer*>(child)) {
            applyToLayer(info, "level-info");
        } else if (auto* edit = typeinfo_cast<EditLevelLayer*>(child)) {
            applyToLayer(edit, "edit-level");
        } else if (auto* list = typeinfo_cast<LevelListLayer*>(child)) {
            applyToLayer(list, "level-lists");
        } else if (auto* gsel = typeinfo_cast<GauntletSelectLayer*>(child)) {
            applyToLayer(gsel, "gauntlets");
        } else if (auto* gaunt = typeinfo_cast<GauntletLayer*>(child)) {
            applyToLayer(gaunt, "gauntlets");
        } else if (auto* lb = typeinfo_cast<LeaderboardsLayer*>(child)) {
            applyToLayer(lb, "leaderboards");
        } else if (auto* tr = typeinfo_cast<SecretRewardsLayer*>(child)) {
            applyToLayer(tr, "treasure-room");
        } else if (auto* tower = typeinfo_cast<LevelAreaLayer*>(child)) {
            applyToLayer(tower, "tower");
        } else if (auto* towerIn = typeinfo_cast<LevelAreaInnerLayer*>(child)) {
            applyToLayer(towerIn, "tower");
        } else if (auto* sec1 = typeinfo_cast<SecretLayer*>(child)) {
            applyToLayer(sec1, "vaults");
        } else if (auto* sec2 = typeinfo_cast<SecretLayer2*>(child)) {
            applyToLayer(sec2, "vaults");
        } else if (auto* sec3 = typeinfo_cast<SecretLayer3*>(child)) {
            applyToLayer(sec3, "vaults");
        } else if (auto* sec4 = typeinfo_cast<SecretLayer4*>(child)) {
            applyToLayer(sec4, "vaults");
        }
    }
}

}

using namespace avsqol;

class $modify(AVSBgMenuGameLayer, MenuGameLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("MenuGameLayer::init", "geode.node-ids");
    }

    bool init() {
        if (!MenuGameLayer::init()) return false;
        BackgroundManager::get().applyToMainMenuGameLayer(this);
        return true;
    }

    void update(float dt) {
        MenuGameLayer::update(dt);
        if (this->getUserObject(kMainMenuHideFlag)) {
            setMainMenuExtrasVisible(this, false);
        }
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent* event) {
        if (this->getUserObject(kMainMenuHideFlag)) return false;
        return MenuGameLayer::ccTouchBegan(touch, event);
    }
};

class $modify(AVSBgCreatorLayer, CreatorLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("CreatorLayer::init", "geode.node-ids");
    }
    bool init() {
        if (!CreatorLayer::init()) return false;
        BackgroundManager::get().applyToLayer(this, "creator-layer");
        return true;
    }
};

class $modify(AVSBgLevelSelectLayer, LevelSelectLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("LevelSelectLayer::init", "geode.node-ids");
    }
    bool init(int page) {
        if (!LevelSelectLayer::init(page)) return false;
        BackgroundManager::get().applyToLayer(this, "level-select");
        return true;
    }
};

class $modify(AVSBgLevelSearchLayer, LevelSearchLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("LevelSearchLayer::init", "geode.node-ids");
    }
    bool init(int type) {
        if (!LevelSearchLayer::init(type)) return false;
        BackgroundManager::get().applyToLayer(this, "level-search");
        return true;
    }
};

class $modify(AVSBgLevelBrowserLayer, LevelBrowserLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("LevelBrowserLayer::init", "geode.node-ids");
    }
    bool init(GJSearchObject* obj) {
        if (!LevelBrowserLayer::init(obj)) return false;
        if (!m_isOverlay) {
            BackgroundManager::get().applyToLayer(this, "level-browser");
        }
        return true;
    }
};

class $modify(AVSBgLevelInfoLayer, LevelInfoLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("LevelInfoLayer::init", "geode.node-ids");
    }
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        BackgroundManager::get().applyToLayer(this, "level-info");
        return true;
    }
};

class $modify(AVSBgEditLevelLayer, EditLevelLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("EditLevelLayer::init", "geode.node-ids");
    }
    bool init(GJGameLevel* level) {
        if (!EditLevelLayer::init(level)) return false;
        BackgroundManager::get().applyToLayer(this, "edit-level");
        return true;
    }
};

class $modify(AVSBgLevelListLayer, LevelListLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("LevelListLayer::init", "geode.node-ids");
    }
    bool init(GJLevelList* list) {
        if (!LevelListLayer::init(list)) return false;
        BackgroundManager::get().applyToLayer(this, "level-lists");
        return true;
    }
};

class $modify(AVSBgGarageLayer, GJGarageLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("GJGarageLayer::init", "geode.node-ids");
    }
    bool init() {
        if (!GJGarageLayer::init()) return false;
        BackgroundManager::get().applyToLayer(this, "garage");
        return true;
    }
};

class $modify(AVSBgGauntletSelectLayer, GauntletSelectLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("GauntletSelectLayer::init", "geode.node-ids");
    }
    bool init(int type) {
        if (!GauntletSelectLayer::init(type)) return false;
        BackgroundManager::get().applyToLayer(this, "gauntlets");
        return true;
    }
};

class $modify(AVSBgGauntletLayer, GauntletLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("GauntletLayer::init", "geode.node-ids");
    }
    bool init(GauntletType type) {
        if (!GauntletLayer::init(type)) return false;
        BackgroundManager::get().applyToLayer(this, "gauntlets");
        return true;
    }
};

class $modify(AVSBgLeaderboardsLayer, LeaderboardsLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("LeaderboardsLayer::init", "geode.node-ids");
    }
    bool init(LeaderboardType type, LeaderboardStat stat) {
        if (!LeaderboardsLayer::init(type, stat)) return false;
        BackgroundManager::get().applyToLayer(this, "leaderboards");
        return true;
    }
};

class $modify(AVSBgSecretRewardsLayer, SecretRewardsLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("SecretRewardsLayer::init", "geode.node-ids");
    }
    bool init(bool p0) {
        if (!SecretRewardsLayer::init(p0)) return false;
        BackgroundManager::get().applyToLayer(this, "treasure-room");
        return true;
    }
};

class $modify(AVSBgLevelAreaLayer, LevelAreaLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("LevelAreaLayer::init", "geode.node-ids");
    }
    bool init() {
        if (!LevelAreaLayer::init()) return false;
        BackgroundManager::get().applyToLayer(this, "tower");
        return true;
    }
};

class $modify(AVSBgLevelAreaInnerLayer, LevelAreaInnerLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("LevelAreaInnerLayer::init", "geode.node-ids");
    }
    bool init(bool a) {
        if (!LevelAreaInnerLayer::init(a)) return false;
        BackgroundManager::get().applyToLayer(this, "tower");
        return true;
    }
};

class $modify(AVSBgSecretLayer, SecretLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("SecretLayer::init", "geode.node-ids");
    }
    bool init() {
        if (!SecretLayer::init()) return false;
        BackgroundManager::get().applyToLayer(this, "vaults");
        return true;
    }
};

class $modify(AVSBgSecretLayer2, SecretLayer2) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("SecretLayer2::init", "geode.node-ids");
    }
    bool init() {
        if (!SecretLayer2::init()) return false;
        BackgroundManager::get().applyToLayer(this, "vaults");
        return true;
    }
};

class $modify(AVSBgSecretLayer3, SecretLayer3) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("SecretLayer3::init", "geode.node-ids");
    }
    bool init() {
        if (!SecretLayer3::init()) return false;
        BackgroundManager::get().applyToLayer(this, "vaults");
        return true;
    }
};

class $modify(AVSBgSecretLayer4, SecretLayer4) {
    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("SecretLayer4::init", "geode.node-ids");
    }
    bool init() {
        if (!SecretLayer4::init()) return false;
        BackgroundManager::get().applyToLayer(this, "vaults");
        return true;
    }
};

$on_mod(Loaded) {
    BackgroundManager::get().ensureLoaded();
    geode::listenForSettingChanges<bool>("custom-menu-backgrounds", [](bool) {
        BackgroundManager::get().refreshOpenScenes();
    });
}
