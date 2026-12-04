#pragma once

#include <Geode/Geode.hpp>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace avsqol {

struct UncroppedBg {
    std::string id;
    std::string name;
    std::string fileName;
    std::string thumbName;
    uint64_t fileSize = 0;
    uint64_t contentHash = 0;
    int width = 0;
    int height = 0;
};

struct CroppedBg {
    std::string id;
    std::string name;
    std::string fileName;
    std::string thumbName;
    std::string sourceId;
    uint64_t fileSize = 0;
    uint64_t contentHash = 0;
    int width = 0;
    int height = 0;
};

struct SpotBgEntry {
    std::string croppedId;
    double weight = 100.0;
    uint8_t colorR = 255;
    uint8_t colorG = 255;
    uint8_t colorB = 255;
};

struct SpotPoolConfig {
    std::vector<SpotBgEntry> entries;
};

struct BgSpotDef {
    char const* key;
    char const* displayName;
};

struct ResolvedBackground {
    std::filesystem::path imagePath;
    cocos2d::ccColor3B tint{ 255, 255, 255 };
    bool active = false;
};

class BackgroundManager {
public:
    static BackgroundManager& get();

    static std::vector<BgSpotDef> const& spotDefinitions();

    void ensureLoaded();
    void saveConfig();

    std::filesystem::path baseDir() const;
    std::filesystem::path uncroppedDir() const;
    std::filesystem::path croppedDir() const;
    std::filesystem::path thumbsDir() const;

    std::filesystem::path uncroppedImagePath(UncroppedBg const& item) const;
    std::filesystem::path uncroppedThumbPath(UncroppedBg const& item) const;
    std::filesystem::path croppedImagePath(CroppedBg const& item) const;
    std::filesystem::path croppedThumbPath(CroppedBg const& item) const;

    std::vector<UncroppedBg> const& uncroppedList() const;
    std::vector<CroppedBg> const& croppedList() const;
    std::string const& activeCroppedId() const;
    int itemsPerPage() const;
    void setItemsPerPage(int count);

    UncroppedBg const* findUncropped(std::string const& id) const;
    CroppedBg const* findCropped(std::string const& id) const;

    void setActiveCroppedId(std::string const& id);
    bool renameUncropped(std::string const& id, std::string const& newName);
    bool renameCropped(std::string const& id, std::string const& newName);
    bool deleteUncropped(std::string const& id);
    bool deleteCropped(std::string const& id);

    struct ImportResult {
        bool ok = false;
        bool alreadyExisted = false;
        bool wasCroppedDuplicate = false;
        std::string existingId;
        std::string message;
    };

    ImportResult importUncroppedFile(std::filesystem::path const& srcPath);

    bool saveCroppedFromRender(
        std::string const& existingCropId,
        std::string const& sourceUncroppedId,
        std::string const& name,
        cocos2d::CCSprite* sourceSprite,
        cocos2d::CCSize previewFrameSize,
        cocos2d::CCPoint panOffset,
        float scaleInPreview,
        float rotationDeg
    );

    SpotPoolConfig getSpotConfig(std::string const& spotKey) const;
    void setSpotConfig(std::string const& spotKey, SpotPoolConfig const& cfg);
    void clearSpotConfig(std::string const& spotKey);
    bool hasCustomSpot(std::string const& spotKey) const;

    ResolvedBackground resolveForSpot(std::string const& spotKey);
    void applyToLayer(cocos2d::CCNode* layer, std::string const& spotKey);
    void applyToMainMenuGameLayer(MenuGameLayer* layer);
    void refreshOpenScenes();

private:
    BackgroundManager() = default;

    std::string generateUniqueId(std::string const& prefix) const;
    bool buildThumbnailFile(std::filesystem::path const& srcImagePath, std::filesystem::path const& dstThumbPath);
    void removeCachedTexture(std::filesystem::path const& p) const;

    bool m_loaded = false;
    std::vector<UncroppedBg> m_uncropped;
    std::vector<CroppedBg> m_cropped;
    std::string m_activeCroppedId;
    int m_itemsPerPage = 12;
    std::map<std::string, SpotPoolConfig> m_spots;
};

}
