#include <Geode/Geode.hpp>
#include <Geode/modify/InfoLayer.hpp>
#include <Geode/modify/GameLevelManager.hpp>
#include <Geode/utils/NodeIDs.hpp>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "BlockedUsersTracker.hpp"

using namespace geode::prelude;
using namespace avsqol;

namespace {
    constexpr float kStreamDelaySec = 0.70f;
    constexpr float kAutoRefreshIntervalSec = 1.75f;
    constexpr float kRateLimitBackoffSec = 2.2f;

    int getConfiguredMaxPages() {
        return std::clamp(static_cast<int>(Mod::get()->getSettingValue<int64_t>("comment-search-pages")), 5, 200);
    }

    std::string toLowerCopy(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return s;
    }

    bool isAllDigits(std::string const& s) {
        if (s.empty()) return false;
        return std::all_of(s.begin(), s.end(), [](unsigned char c) {
            return std::isdigit(c) != 0;
        });
    }

    template <typename T>
    std::string extractCommentText(T* comment) {
        if constexpr (requires { comment->m_commentString; }) {
            return comment->m_commentString;
        } else if constexpr (requires { comment->m_comment; }) {
            return comment->m_comment;
        } else if constexpr (requires { comment->m_commentText; }) {
            return comment->m_commentText;
        } else {
            return "";
        }
    }

    template <typename T>
    std::string extractCommentUsername(T* comment) {
        if constexpr (requires { comment->m_userName; }) {
            if (!comment->m_userName.empty()) return comment->m_userName;
        }
        if constexpr (requires { comment->m_userScore; }) {
            if (comment->m_userScore && !comment->m_userScore->m_userName.empty()) {
                return comment->m_userScore->m_userName;
            }
        }
        if (auto* glm = GameLevelManager::sharedState()) {
            if (comment->m_accountID > 0) {
                auto n = glm->tryGetUsername(comment->m_accountID);
                if (!n.empty() && n != "-") return n;
            }
            if (comment->m_userID > 0) {
                auto n = glm->userNameForUserID(comment->m_userID);
                if (!n.empty() && n != "-") return n;
            }
        }
        return "";
    }

    struct ResolvedUserInfo {
        std::string userName;
        int userID = 0;
        int accountID = 0;
        int cubeID = 1;
        int color1 = 0;
        int color2 = 3;
        int color3 = 0;
        bool glow = false;
    };

    class UserLookupCache {
    public:
        std::map<std::string, ResolvedUserInfo> byQueryLower;
        std::vector<std::pair<std::string, InfoLayer*>> pendingListeners;

        static UserLookupCache& get() {
            static UserLookupCache instance;
            return instance;
        }

        void rememberScore(GJUserScore* score) {
            if (!score) return;
            ResolvedUserInfo info;
            info.userName = score->m_userName;
            info.userID = score->m_userID;
            info.accountID = score->m_accountID;
            info.cubeID = score->m_playerCube > 0 ? score->m_playerCube : (score->m_iconID > 0 ? score->m_iconID : 1);
            info.color1 = score->m_color1;
            info.color2 = score->m_color2;
            info.color3 = score->m_color3;
            info.glow = score->m_glowEnabled || score->m_special == 2;

            if (!info.userName.empty()) {
                byQueryLower[toLowerCopy(info.userName)] = info;
            }
            if (info.userID > 0) {
                byQueryLower[fmt::format("{}", info.userID)] = info;
            }
            if (info.accountID > 0) {
                byQueryLower[fmt::format("{}", info.accountID)] = info;
            }
        }

        void rememberComment(GJComment* comment) {
            if (!comment) return;
            if constexpr (requires { comment->m_userScore; }) {
                if (comment->m_userScore) {
                    if (comment->m_userScore->m_userName.empty()) {
                        auto name = extractCommentUsername(comment);
                        if (!name.empty()) {
                            comment->m_userScore->m_userName = name;
                        }
                    }
                    rememberScore(comment->m_userScore);
                    return;
                }
            }
            auto name = extractCommentUsername(comment);
            if (!name.empty() && (comment->m_userID > 0 || comment->m_accountID > 0)) {
                ResolvedUserInfo info;
                info.userName = name;
                info.userID = comment->m_userID;
                info.accountID = comment->m_accountID;
                if (!byQueryLower.contains(toLowerCopy(name))) {
                    byQueryLower[toLowerCopy(name)] = info;
                }
                if (info.userID > 0 && !byQueryLower.contains(fmt::format("{}", info.userID))) {
                    byQueryLower[fmt::format("{}", info.userID)] = info;
                }
                if (info.accountID > 0 && !byQueryLower.contains(fmt::format("{}", info.accountID))) {
                    byQueryLower[fmt::format("{}", info.accountID)] = info;
                }
            }
        }

        std::optional<ResolvedUserInfo> find(std::string const& q) const {
            auto it = byQueryLower.find(toLowerCopy(q));
            if (it != byQueryLower.end()) return it->second;
            return std::nullopt;
        }
    };

    std::optional<double> parseDurationToSeconds(std::string raw) {
        raw = toLowerCopy(raw);
        if (raw.empty()) return std::nullopt;

        size_t numEnd = 0;
        while (numEnd < raw.size() && (std::isdigit(static_cast<unsigned char>(raw[numEnd])) || raw[numEnd] == '.')) {
            ++numEnd;
        }
        if (numEnd == 0) return std::nullopt;

        auto valRes = geode::utils::numFromString<double>(raw.substr(0, numEnd));
        if (!valRes) return std::nullopt;
        double val = valRes.unwrap();
        std::string unit = raw.substr(numEnd);

        if (unit.empty() || unit == "d" || unit == "day" || unit == "days") return val * 86400.0;
        if (unit == "s" || unit == "sec" || unit == "secs" || unit == "second" || unit == "seconds") return val;
        if (unit == "m" || unit == "min" || unit == "mins" || unit == "minute" || unit == "minutes") return val * 60.0;
        if (unit == "h" || unit == "hr" || unit == "hrs" || unit == "hour" || unit == "hours") return val * 3600.0;
        if (unit == "w" || unit == "wk" || unit == "wks" || unit == "week" || unit == "weeks") return val * 604800.0;
        if (unit == "mo" || unit == "mon" || unit == "month" || unit == "months") return val * 2592000.0;
        if (unit == "y" || unit == "yr" || unit == "yrs" || unit == "year" || unit == "years") return val * 31536000.0;
        return std::nullopt;
    }

    std::optional<double> parseUploadAgeSeconds(std::string const& uploadDate) {
        if (uploadDate.empty()) return std::nullopt;
        std::string lower = toLowerCopy(uploadDate);
        if (lower.find("just") != std::string::npos || lower.find("now") != std::string::npos) return 0.0;
        if (lower.find("yesterday") != std::string::npos) return 86400.0;

        std::istringstream iss(lower);
        double num = 0.0;
        std::string unit;
        if (iss >> num >> unit) {
            if (unit.starts_with("sec")) return num;
            if (unit.starts_with("min")) return num * 60.0;
            if (unit.starts_with("hour") || unit.starts_with("hr")) return num * 3600.0;
            if (unit.starts_with("day")) return num * 86400.0;
            if (unit.starts_with("week") || unit.starts_with("wk")) return num * 604800.0;
            if (unit.starts_with("month") || unit.starts_with("mo")) return num * 2592000.0;
            if (unit.starts_with("year") || unit.starts_with("yr")) return num * 31536000.0;
        }
        return std::nullopt;
    }

    struct IntRangeFilter {
        bool active = false;
        std::optional<int> minVal;
        std::optional<int> maxVal;
    };

    IntRangeFilter parseIntRange(std::string const& expr) {
        IntRangeFilter f;
        if (expr.empty()) return f;

        auto dots = expr.find("..");
        if (dots != std::string::npos) {
            auto a = expr.substr(0, dots);
            auto b = expr.substr(dots + 2);
            if (!a.empty()) {
                if (auto r = geode::utils::numFromString<int>(a)) f.minVal = r.unwrap();
            }
            if (!b.empty()) {
                if (auto r = geode::utils::numFromString<int>(b)) f.maxVal = r.unwrap();
            }
            f.active = f.minVal.has_value() || f.maxVal.has_value();
            return f;
        }

        if (expr.starts_with(">=")) {
            if (auto r = geode::utils::numFromString<int>(expr.substr(2))) {
                f.minVal = r.unwrap();
                f.active = true;
            }
        } else if (expr.starts_with("<=")) {
            if (auto r = geode::utils::numFromString<int>(expr.substr(2))) {
                f.maxVal = r.unwrap();
                f.active = true;
            }
        } else if (expr.starts_with(">")) {
            if (auto r = geode::utils::numFromString<int>(expr.substr(1))) {
                f.minVal = r.unwrap() + 1;
                f.active = true;
            }
        } else if (expr.starts_with("<")) {
            if (auto r = geode::utils::numFromString<int>(expr.substr(1))) {
                f.maxVal = r.unwrap() - 1;
                f.active = true;
            }
        } else if (auto r = geode::utils::numFromString<int>(expr)) {
            f.minVal = r.unwrap();
            f.active = true;
        }
        return f;
    }

    struct ParsedCommentQuery {
        std::vector<std::string> includeTerms;
        std::vector<std::string> excludeTerms;
        std::string userFilter;
        std::optional<int> userNumericFilter;
        std::optional<double> minAgeSec;
        std::optional<double> maxAgeSec;
        IntRangeFilter likesFilter;
        IntRangeFilter percentFilter;
        bool requirePercent = false;
        int startPage = 0;
        int endPage = 24;
        bool hasExplicitPages = false;
        int sortOverride = -1;

        static std::vector<std::string> tokenize(std::string const& input) {
            std::vector<std::string> tokens;
            std::string cur;
            bool inQuotes = false;
            for (size_t i = 0; i < input.size(); ++i) {
                char c = input[i];
                if (c == '"') {
                    inQuotes = !inQuotes;
                    continue;
                }
                if (!inQuotes && std::isspace(static_cast<unsigned char>(c))) {
                    if (!cur.empty()) {
                        tokens.push_back(cur);
                        cur.clear();
                    }
                } else {
                    cur.push_back(c);
                }
            }
            if (!cur.empty()) tokens.push_back(cur);
            return tokens;
        }

        static ParsedCommentQuery parse(std::string const& input, int defaultPages) {
            ParsedCommentQuery q;
            q.endPage = std::max(0, defaultPages - 1);
            for (auto const& tok : tokenize(input)) {
                auto lower = toLowerCopy(tok);
                if (lower.starts_with("user:") || lower.starts_with("from:")) {
                    auto val = tok.substr(tok.find(':') + 1);
                    if (!val.empty()) {
                        q.userFilter = val;
                        if (isAllDigits(val)) {
                            if (auto num = geode::utils::numFromString<int>(val)) {
                                q.userNumericFilter = num.unwrap();
                            }
                        }
                    }
                } else if (lower.starts_with("time:")) {
                    auto val = lower.substr(5);
                    auto dots = val.find("..");
                    if (dots != std::string::npos) {
                        auto d1 = parseDurationToSeconds(val.substr(0, dots));
                        auto d2 = parseDurationToSeconds(val.substr(dots + 2));
                        if (d1 && d2) {
                            q.minAgeSec = std::min(*d1, *d2);
                            q.maxAgeSec = std::max(*d1, *d2);
                        } else if (d1) {
                            q.minAgeSec = *d1;
                        } else if (d2) {
                            q.maxAgeSec = *d2;
                        }
                    } else if (auto d = parseDurationToSeconds(val)) {
                        q.maxAgeSec = *d;
                    }
                } else if (lower.starts_with("after:")) {
                    if (auto d = parseDurationToSeconds(lower.substr(6))) {
                        q.maxAgeSec = *d;
                    }
                } else if (lower.starts_with("before:")) {
                    if (auto d = parseDurationToSeconds(lower.substr(7))) {
                        q.minAgeSec = *d;
                    }
                } else if (lower.starts_with("likes:")) {
                    q.likesFilter = parseIntRange(lower.substr(6));
                } else if (lower.starts_with("percent:") || lower.starts_with("pct:")) {
                    q.percentFilter = parseIntRange(lower.substr(lower.find(':') + 1));
                } else if (lower == "has:percent" || lower == "has:pct") {
                    q.requirePercent = true;
                } else if (lower.starts_with("pages:") || lower.starts_with("page:")) {
                    auto val = lower.substr(lower.find(':') + 1);
                    auto dots = val.find("..");
                    if (dots != std::string::npos) {
                        auto p1 = geode::utils::numFromString<int>(val.substr(0, dots)).unwrapOr(1);
                        auto p2 = geode::utils::numFromString<int>(val.substr(dots + 2)).unwrapOr(defaultPages);
                        q.startPage = std::max(0, p1 - 1);
                        q.endPage = std::clamp(p2 - 1, q.startPage, 199);
                        q.hasExplicitPages = true;
                    } else if (auto count = geode::utils::numFromString<int>(val)) {
                        q.startPage = 0;
                        q.endPage = std::clamp(count.unwrap() - 1, 0, 199);
                        q.hasExplicitPages = true;
                    }
                } else if (lower == "sort:likes" || lower == "sort:top") {
                    q.sortOverride = 1;
                } else if (lower == "sort:recent" || lower == "sort:new") {
                    q.sortOverride = 0;
                } else if (lower.size() > 1 && lower[0] == '-') {
                    q.excludeTerms.push_back(lower.substr(1));
                } else {
                    q.includeTerms.push_back(lower);
                }
            }
            return q;
        }

        bool matches(GJComment* comment, std::optional<ResolvedUserInfo> const& resolvedUser) const {
            if (!comment || comment->m_commentDeleted) return false;

            auto textLower = toLowerCopy(extractCommentText(comment));
            for (auto const& term : includeTerms) {
                if (textLower.find(term) == std::string::npos) return false;
            }
            for (auto const& ex : excludeTerms) {
                if (!ex.empty() && textLower.find(ex) != std::string::npos) return false;
            }

            if (!userFilter.empty()) {
                auto uname = toLowerCopy(extractCommentUsername(comment));
                bool userMatched = false;

                if (resolvedUser) {
                    if (resolvedUser->accountID > 0 && comment->m_accountID == resolvedUser->accountID) userMatched = true;
                    if (resolvedUser->userID > 0 && comment->m_userID == resolvedUser->userID) userMatched = true;
                    if (!resolvedUser->userName.empty() && uname == toLowerCopy(resolvedUser->userName)) userMatched = true;
                }

                if (!userMatched && userNumericFilter) {
                    if (comment->m_userID == *userNumericFilter || comment->m_accountID == *userNumericFilter) {
                        userMatched = true;
                    }
                }

                if (!userMatched) {
                    auto targetLower = toLowerCopy(userFilter);
                    if (!uname.empty() && uname.find(targetLower) != std::string::npos) {
                        userMatched = true;
                    }
                }

                if (!userMatched) return false;
            }

            if (minAgeSec || maxAgeSec) {
                auto age = parseUploadAgeSeconds(comment->m_uploadDate);
                if (!age) return false;
                if (minAgeSec && *age < *minAgeSec) return false;
                if (maxAgeSec && *age > *maxAgeSec) return false;
            }

            if (likesFilter.active) {
                if (likesFilter.minVal && comment->m_likeCount < *likesFilter.minVal) return false;
                if (likesFilter.maxVal && comment->m_likeCount > *likesFilter.maxVal) return false;
            }

            if (requirePercent && comment->m_percentage <= 0) return false;

            if (percentFilter.active) {
                if (percentFilter.minVal && comment->m_percentage < *percentFilter.minVal) return false;
                if (percentFilter.maxVal && comment->m_percentage > *percentFilter.maxVal) return false;
            }

            return true;
        }
    };

    void parseUserListResponse(std::string const& response) {
        if (response.empty() || response == "-1" || response == "-2") return;

        auto users = geode::utils::string::split(response, "|");
        for (auto const& entry : users) {
            auto colonPos = entry.find(':');
            if (colonPos == std::string::npos) continue;

            auto hashPos = entry.find('#');
            auto cleanEntry = hashPos != std::string::npos ? entry.substr(0, hashPos) : entry;
            auto parts = geode::utils::string::split(cleanEntry, ":");

            ResolvedUserInfo info;
            for (size_t i = 0; i + 1 < parts.size(); i += 2) {
                auto const& k = parts[i];
                auto const& v = parts[i + 1];
                if (k == "1") info.userName = v;
                else if (k == "2") info.userID = geode::utils::numFromString<int>(v).unwrapOr(0);
                else if (k == "16") info.accountID = geode::utils::numFromString<int>(v).unwrapOr(0);
                else if (k == "9") info.cubeID = geode::utils::numFromString<int>(v).unwrapOr(1);
                else if (k == "10") info.color1 = geode::utils::numFromString<int>(v).unwrapOr(0);
                else if (k == "11") info.color2 = geode::utils::numFromString<int>(v).unwrapOr(3);
                else if (k == "15") info.glow = geode::utils::numFromString<int>(v).unwrapOr(0) >= 2;
                else if (k == "28") info.glow = info.glow || geode::utils::numFromString<int>(v).unwrapOr(0) > 0;
                else if (k == "51") info.color3 = geode::utils::numFromString<int>(v).unwrapOr(0);
            }

            if (!info.userName.empty() || info.userID > 0 || info.accountID > 0) {
                if (!info.userName.empty()) {
                    UserLookupCache::get().byQueryLower[toLowerCopy(info.userName)] = info;
                }
                if (info.userID > 0) {
                    UserLookupCache::get().byQueryLower[fmt::format("{}", info.userID)] = info;
                }
                if (info.accountID > 0) {
                    UserLookupCache::get().byQueryLower[fmt::format("{}", info.accountID)] = info;
                }
            }
        }
    }

    CCNode* createSpriteOrFrame(char const* customSprite, char const* fallbackFrame, float maxDim) {
        CCSprite* spr = CCSprite::create(customSprite);
        if (!spr) {
            spr = CCSprite::createWithSpriteFrameName(fallbackFrame);
        }
        if (!spr) return nullptr;
        geode::cocos::limitNodeSize(spr, { maxDim, maxDim }, 1.f, 0.05f);
        return spr;
    }

    CCNode* createPauseButtonVisual(float sizePt) {
        if (auto* custom = CCSprite::create("pause.png"_spr)) {
            geode::cocos::limitNodeSize(custom, { sizePt, sizePt }, 1.f, 0.05f);
            return custom;
        }

        auto* bars = CCNode::create();
        bars->setContentSize({ 14.f, 14.f });
        bars->setAnchorPoint({ 0.5f, 0.5f });

        auto* leftBar = CCLayerColor::create({ 255, 255, 255, 255 }, 3.5f, 11.f);
        leftBar->ignoreAnchorPointForPosition(false);
        leftBar->setAnchorPoint({ 0.5f, 0.5f });
        leftBar->setPosition({ 4.f, 7.f });

        auto* rightBar = CCLayerColor::create({ 255, 255, 255, 255 }, 3.5f, 11.f);
        rightBar->ignoreAnchorPointForPosition(false);
        rightBar->setAnchorPoint({ 0.5f, 0.5f });
        rightBar->setPosition({ 10.f, 7.f });

        bars->addChild(leftBar);
        bars->addChild(rightBar);

        auto* circle = CircleButtonSprite::create(
            bars,
            CircleBaseColor::Blue,
            CircleBaseSize::Small
        );
        if (circle) {
            geode::cocos::limitNodeSize(circle, { sizePt, sizePt }, 1.f, 0.05f);
        }
        return circle;
    }

    struct FilterTapHit {
        CCNode* targetNode = nullptr;
        std::function<void()> callback;
    };

    class SidebarTapLayer : public CCLayer {
    public:
        CCNode* m_clipBox = nullptr;
        CCNode* m_contentLayer = nullptr;
        std::vector<FilterTapHit> m_hits;
        CCPoint m_startWorld{};
        bool m_tracking = false;
        bool m_moved = false;

        static SidebarTapLayer* create(CCNode* clipBox, CCNode* contentLayer) {
            auto* ret = new SidebarTapLayer();
            if (ret && ret->init()) {
                ret->m_clipBox = clipBox;
                ret->m_contentLayer = contentLayer;
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }

        bool init() override {
            if (!CCLayer::init()) return false;
            this->setTouchMode(kCCTouchesOneByOne);
            this->setTouchEnabled(true);
            return true;
        }

        void registerWithTouchDispatcher() override {
            CCDirector::get()->getTouchDispatcher()->addTargetedDelegate(this, -135, false);
        }

        bool isInsideClipBox(CCPoint worldPt) const {
            if (!m_clipBox) return false;
            auto local = m_clipBox->convertToNodeSpace(worldPt);
            auto size = m_clipBox->getContentSize();
            return local.x >= 0.f && local.y >= 0.f && local.x <= size.width && local.y <= size.height;
        }

        bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
            if (!this->isVisible() || !m_clipBox || !m_contentLayer) return false;
            auto worldPt = touch->getLocation();
            if (!isInsideClipBox(worldPt)) {
                m_tracking = false;
                return false;
            }
            m_startWorld = worldPt;
            m_tracking = true;
            m_moved = false;
            return true;
        }

        void ccTouchMoved(CCTouch* touch, CCEvent*) override {
            if (!m_tracking) return;
            if (ccpDistance(touch->getLocation(), m_startWorld) > 8.f) {
                m_moved = true;
            }
        }

        void ccTouchEnded(CCTouch* touch, CCEvent*) override {
            if (!m_tracking) return;
            bool wasTap = !m_moved;
            m_tracking = false;
            if (!wasTap) return;

            auto worldPt = touch->getLocation();
            if (!isInsideClipBox(worldPt)) return;

            for (auto const& hit : m_hits) {
                if (!hit.targetNode || !hit.callback) continue;
                auto local = hit.targetNode->convertToNodeSpace(worldPt);
                auto size = hit.targetNode->getContentSize();
                if (local.x >= 0.f && local.y >= 0.f && local.x <= size.width && local.y <= size.height) {
                    hit.callback();
                    return;
                }
            }
        }

        void ccTouchCancelled(CCTouch*, CCEvent*) override {
            m_tracking = false;
            m_moved = false;
        }
    };
}

class $modify(AVSCommentSearchInfoLayer, InfoLayer) {
    struct Fields {
        Ref<CCNode> m_sidebarRoot;
        Ref<geode::TextInput> m_searchInput;
        Ref<CCLabelBMFont> m_statusLabel;
        Ref<CCMenuItemSpriteExtra> m_clearBtn;
        Ref<CCMenuItemSpriteExtra> m_autoPlayBtn;
        Ref<CCMenuItemSpriteExtra> m_autoPauseBtn;
        Ref<SimplePlayer> m_userCubePreview;
        Ref<CCLabelBMFont> m_userPreviewLabel;
        Ref<CCLabelBMFont> m_pagesValueLabel;
        Ref<CCLabelBMFont> m_timeValueLabel;
        Ref<CCLabelBMFont> m_likesValueLabel;
        Ref<CCLabelBMFont> m_percentValueLabel;
        Ref<CCLabelBMFont> m_sortValueLabel;
        Ref<SidebarTapLayer> m_tapLayer;
        Ref<CCArray> m_matches;

        bool m_searching = false;
        bool m_autoRefreshing = false;
        int m_currentSearchPage = 0;
        int m_maxSearchPage = 24;
        int m_pagesScanned = 0;
        int m_consecutiveErrors = 0;
        int m_autoRefreshErrors = 0;
        int m_pagesSetting = 25;
        int m_timePresetIdx = 0;
        int m_likesPresetIdx = 0;
        int m_percentPresetIdx = 0;
        int m_sortPresetIdx = 0;
        double m_pageRequestTime = 0.0;
        double m_lastManualRefreshTime = 0.0;
        std::string m_pendingLookupQuery;
        ParsedCommentQuery m_activeQuery;
        std::optional<ResolvedUserInfo> m_resolvedUser;
    };

    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("InfoLayer::init", "geode.node-ids");
    }

    int resolveCommentTargetID() const {
        if (m_score) return m_score->m_userID;
        if (m_levelList) return -m_levelList->m_listID;
        if (m_level) return m_level->m_levelID.value();
        return 0;
    }

    void updateStatusText(std::string const& text) {
        if (!m_fields->m_statusLabel) return;
        m_fields->m_statusLabel->setString(text.c_str());
        m_fields->m_statusLabel->limitLabelWidth(112.f, 0.30f, 0.12f);
        m_fields->m_statusLabel->setVisible(!text.empty());
    }

    void updateResolvedUserUI(std::optional<ResolvedUserInfo> const& info) {
        m_fields->m_resolvedUser = info;
        if (!m_fields->m_userCubePreview || !m_fields->m_userPreviewLabel) return;

        if (!info || info->userName.empty()) {
            m_fields->m_userCubePreview->setVisible(false);
            m_fields->m_userPreviewLabel->setString("Any (tap to set)");
            m_fields->m_userPreviewLabel->setColor({ 255, 232, 200 });
            m_fields->m_userPreviewLabel->setPosition({ 6.f, 10.f });
            m_fields->m_userPreviewLabel->limitLabelWidth(94.f, 0.25f, 0.1f);
            return;
        }

        auto* gm = GameManager::sharedState();
        if (!gm) return;

        auto* cube = m_fields->m_userCubePreview.data();
        cube->updatePlayerFrame(info->cubeID > 0 ? info->cubeID : 1, IconType::Cube);
        cube->setColor(gm->colorForIdx(info->color1));
        cube->setSecondColor(gm->colorForIdx(info->color2));
        cube->tryEnableCustomGlowColor(info->color3);
        if constexpr (requires { cube->m_hasGlowOutline = true; }) {
            cube->m_hasGlowOutline = info->glow;
        }
        cube->updateColors();
        cube->setVisible(true);

        m_fields->m_userPreviewLabel->setString(info->userName.c_str());
        m_fields->m_userPreviewLabel->setColor({ 255, 225, 110 });
        m_fields->m_userPreviewLabel->setPosition({ 24.f, 10.f });
        m_fields->m_userPreviewLabel->limitLabelWidth(80.f, 0.27f, 0.1f);
    }

    void rewriteQueryPrefix(std::string const& prefixKey, std::string const& newToken) {
        if (!m_fields->m_searchInput) return;
        auto cur = m_fields->m_searchInput->getString();
        auto tokens = ParsedCommentQuery::tokenize(cur);
        std::string rebuilt;
        bool replaced = false;

        for (auto const& tok : tokens) {
            auto lower = toLowerCopy(tok);
            bool isTarget = lower.starts_with(prefixKey);
            if (prefixKey == "percent:" && (lower.starts_with("pct:") || lower == "has:percent" || lower == "has:pct")) {
                isTarget = true;
            }
            if (isTarget) {
                if (!newToken.empty() && !replaced) {
                    if (!rebuilt.empty()) rebuilt += ' ';
                    rebuilt += newToken;
                    replaced = true;
                }
                continue;
            }
            if (!rebuilt.empty()) rebuilt += ' ';
            rebuilt += tok;
        }

        if (!newToken.empty() && !replaced) {
            if (!rebuilt.empty()) rebuilt += ' ';
            rebuilt += newToken;
        }

        m_fields->m_searchInput->setString(rebuilt, false);
    }

    void rewriteUserIdToUsername(ResolvedUserInfo const& info) {
        if (info.userName.empty() || !m_fields->m_searchInput) return;
        auto cur = m_fields->m_searchInput->getString();
        auto tokens = ParsedCommentQuery::tokenize(cur);
        bool changed = false;
        std::string rebuilt;

        for (auto const& tok : tokens) {
            auto lower = toLowerCopy(tok);
            std::string outTok = tok;
            if (lower.starts_with("user:") || lower.starts_with("from:")) {
                auto prefix = tok.substr(0, tok.find(':') + 1);
                auto val = tok.substr(tok.find(':') + 1);
                if (isAllDigits(val)) {
                    outTok = prefix + info.userName;
                    changed = true;
                }
            }
            if (!rebuilt.empty()) rebuilt += ' ';
            rebuilt += outTok;
        }

        if (changed) {
            m_fields->m_searchInput->setString(rebuilt, false);
            m_fields->m_activeQuery = ParsedCommentQuery::parse(rebuilt, m_fields->m_pagesSetting);
        }
    }

    void onUserLookupResolved(std::string const& query) {
        auto found = UserLookupCache::get().find(query);
        if (!found) return;
        rewriteUserIdToUsername(*found);
        updateResolvedUserUI(*found);
    }

    void updateAutoRefreshButtonVisual() {
        bool active = m_fields->m_autoRefreshing;
        if (m_fields->m_autoPlayBtn) {
            m_fields->m_autoPlayBtn->setVisible(!active);
            m_fields->m_autoPlayBtn->setEnabled(!active);
        }
        if (m_fields->m_autoPauseBtn) {
            m_fields->m_autoPauseBtn->setVisible(active);
            m_fields->m_autoPauseBtn->setEnabled(active);
        }
    }

    void setAutoRefreshActive(bool active) {
        this->unschedule(schedule_selector(AVSCommentSearchInfoLayer::onAutoRefreshTick));
        m_fields->m_autoRefreshing = active;
        m_fields->m_autoRefreshErrors = 0;

        if (active) {
            if (m_fields->m_searching) {
                stopSearchStream(false);
            }
            updateStatusText("Live refresh ON");
            this->schedule(schedule_selector(AVSCommentSearchInfoLayer::onAutoRefreshTick), kAutoRefreshIntervalSec);
            this->onAutoRefreshTick(0.f);
        } else if (!m_fields->m_searching) {
            updateStatusText("");
        }

        updateAutoRefreshButtonVisual();
    }

    void performForceRefresh(int pageToLoad) {
        if (auto* glm = GameLevelManager::sharedState()) {
            glm->resetCommentTimersForLevelID(resolveCommentTargetID(), m_mode);
        }
        this->loadPage(pageToLoad, true);
    }

    void onAutoRefreshTick(float) {
        if (!m_fields->m_autoRefreshing) return;
        performForceRefresh(m_page);
    }

    void onToggleAutoRefresh(CCObject*) {
        setAutoRefreshActive(!m_fields->m_autoRefreshing);
    }

    void stopSearchStream(bool restoreOriginalPage) {
        this->unschedule(schedule_selector(AVSCommentSearchInfoLayer::onStreamStep));
        m_fields->m_searching = false;
        if (m_fields->m_clearBtn) {
            m_fields->m_clearBtn->setVisible(false);
        }
        if (restoreOriginalPage) {
            updateStatusText("");
            this->loadPage(0, false);
        }
    }

    void onStreamStep(float) {
        if (!m_fields->m_searching) return;

        if (m_fields->m_currentSearchPage > m_fields->m_maxSearchPage) {
            stopSearchStream(false);
            size_t count = m_fields->m_matches ? m_fields->m_matches->count() : 0;
            updateStatusText(fmt::format("Done: {} hits ({}p)", count, m_fields->m_pagesScanned));
            return;
        }

        using namespace std::chrono;
        m_fields->m_pageRequestTime = duration<double>(steady_clock::now().time_since_epoch()).count();
        this->loadPage(m_fields->m_currentSearchPage, true);
    }

    void scheduleNextStreamPage(float delaySec) {
        this->unschedule(schedule_selector(AVSCommentSearchInfoLayer::onStreamStep));
        this->scheduleOnce(schedule_selector(AVSCommentSearchInfoLayer::onStreamStep), delaySec);
    }

    void onSearchClicked(CCObject*) {
        if (!m_fields->m_searchInput) return;
        if (m_fields->m_autoRefreshing) {
            setAutoRefreshActive(false);
        }

        auto raw = m_fields->m_searchInput->getString();
        if (raw.empty()) {
            stopSearchStream(true);
            updateResolvedUserUI(std::nullopt);
            return;
        }

        m_fields->m_activeQuery = ParsedCommentQuery::parse(raw, m_fields->m_pagesSetting);

        if (m_fields->m_activeQuery.sortOverride >= 0) {
            if (auto* gm = GameManager::sharedState()) {
                bool wantLikes = m_fields->m_activeQuery.sortOverride == 1;
                if (gm->getGameVariable("0069") != wantLikes) {
                    gm->setGameVariable("0069", wantLikes);
                }
            }
        }

        if (!m_fields->m_activeQuery.userFilter.empty()) {
            auto found = UserLookupCache::get().find(m_fields->m_activeQuery.userFilter);
            if (found) {
                rewriteUserIdToUsername(*found);
                updateResolvedUserUI(*found);
            } else {
                updateResolvedUserUI(std::nullopt);
                m_fields->m_pendingLookupQuery = m_fields->m_activeQuery.userFilter;
                UserLookupCache::get().pendingListeners.emplace_back(m_fields->m_activeQuery.userFilter, this);
                if (auto* glm = GameLevelManager::sharedState()) {
                    if (auto* searchObj = GJSearchObject::create(SearchType::Users, m_fields->m_activeQuery.userFilter)) {
                        glm->getUsers(searchObj);
                    }
                }
            }
        } else {
            updateResolvedUserUI(std::nullopt);
        }

        m_fields->m_matches = CCArray::create();
        m_fields->m_searching = true;
        m_fields->m_pagesScanned = 0;
        m_fields->m_consecutiveErrors = 0;
        m_fields->m_currentSearchPage = m_fields->m_activeQuery.startPage;
        m_fields->m_maxSearchPage = m_fields->m_activeQuery.endPage;

        if (m_fields->m_clearBtn) {
            m_fields->m_clearBtn->setVisible(true);
        }

        this->setupCommentsBrowser(m_fields->m_matches);
        updateStatusText(fmt::format("Searching p.{}...", m_fields->m_currentSearchPage + 1));
        scheduleNextStreamPage(0.05f);
    }

    void resetAllFiltersAndSearch() {
        if (m_fields->m_searchInput) {
            m_fields->m_searchInput->setString("", false);
        }
        m_fields->m_timePresetIdx = 0;
        m_fields->m_likesPresetIdx = 0;
        m_fields->m_percentPresetIdx = 0;
        m_fields->m_sortPresetIdx = 0;
        syncFilterCellLabels();
        updateResolvedUserUI(std::nullopt);
        stopSearchStream(true);
    }

    void onClearSearchClicked(CCObject*) {
        resetAllFiltersAndSearch();
    }

    void syncFilterCellLabels() {
        constexpr std::array<char const*, 7> kTimeLabels = { "Any", "< 1h", "< 24h", "< 7d", "< 30d", "< 1y", "1d..30d" };
        constexpr std::array<char const*, 6> kLikesLabels = { "Any", "> 0", ">= 10", ">= 50", ">= 100", "< 0" };
        constexpr std::array<char const*, 4> kPctLabels = { "Any", "Has %", ">= 50%", "100%" };
        constexpr std::array<char const*, 3> kSortLabels = { "Default", "Top Likes", "Recent" };

        if (m_fields->m_pagesValueLabel) {
            m_fields->m_pagesValueLabel->setString(fmt::format("{}p", m_fields->m_pagesSetting).c_str());
        }
        if (m_fields->m_timeValueLabel) {
            m_fields->m_timeValueLabel->setString(kTimeLabels[m_fields->m_timePresetIdx % kTimeLabels.size()]);
        }
        if (m_fields->m_likesValueLabel) {
            m_fields->m_likesValueLabel->setString(kLikesLabels[m_fields->m_likesPresetIdx % kLikesLabels.size()]);
        }
        if (m_fields->m_percentValueLabel) {
            m_fields->m_percentValueLabel->setString(kPctLabels[m_fields->m_percentPresetIdx % kPctLabels.size()]);
        }
        if (m_fields->m_sortValueLabel) {
            m_fields->m_sortValueLabel->setString(kSortLabels[m_fields->m_sortPresetIdx % kSortLabels.size()]);
        }
    }

    void stepPagesSetting(int deltaSign) {
        if (deltaSign < 0) {
            int step = m_fields->m_pagesSetting > 50 ? 25 : 5;
            m_fields->m_pagesSetting = std::max(5, m_fields->m_pagesSetting - step);
        } else {
            int step = m_fields->m_pagesSetting >= 50 ? 25 : 5;
            m_fields->m_pagesSetting = std::min(200, m_fields->m_pagesSetting + step);
        }
        Mod::get()->setSettingValue<int64_t>("comment-search-pages", m_fields->m_pagesSetting);
        syncFilterCellLabels();
    }

    void cycleTimeFilter() {
        constexpr std::array<char const*, 7> kTokens = { "", "time:1h", "time:24h", "time:7d", "time:30d", "time:1y", "time:1d..30d" };
        m_fields->m_timePresetIdx = (m_fields->m_timePresetIdx + 1) % static_cast<int>(kTokens.size());
        rewriteQueryPrefix("time:", kTokens[m_fields->m_timePresetIdx]);
        syncFilterCellLabels();
    }

    void cycleLikesFilter() {
        constexpr std::array<char const*, 6> kTokens = { "", "likes:>0", "likes:>=10", "likes:>=50", "likes:>=100", "likes:<0" };
        m_fields->m_likesPresetIdx = (m_fields->m_likesPresetIdx + 1) % static_cast<int>(kTokens.size());
        rewriteQueryPrefix("likes:", kTokens[m_fields->m_likesPresetIdx]);
        syncFilterCellLabels();
    }

    void cyclePercentFilter() {
        constexpr std::array<char const*, 4> kTokens = { "", "has:percent", "percent:>=50", "percent:100" };
        m_fields->m_percentPresetIdx = (m_fields->m_percentPresetIdx + 1) % static_cast<int>(kTokens.size());
        rewriteQueryPrefix("percent:", kTokens[m_fields->m_percentPresetIdx]);
        syncFilterCellLabels();
    }

    void cycleSortFilter() {
        constexpr std::array<char const*, 3> kTokens = { "", "sort:likes", "sort:recent" };
        m_fields->m_sortPresetIdx = (m_fields->m_sortPresetIdx + 1) % static_cast<int>(kTokens.size());
        rewriteQueryPrefix("sort:", kTokens[m_fields->m_sortPresetIdx]);
        syncFilterCellLabels();
    }

    void focusUserFilterInput() {
        if (!m_fields->m_searchInput) return;
        auto cur = m_fields->m_searchInput->getString();
        auto lower = toLowerCopy(cur);
        if (lower.find("user:") == std::string::npos && lower.find("from:") == std::string::npos) {
            std::string next = cur.empty() ? "user:" : cur + " user:";
            m_fields->m_searchInput->setString(next, false);
        }
        m_fields->m_searchInput->focus();
    }

    void onSearchInfoClicked(CCObject*) {
        std::string body =
            "<cg>Search Bar:</c> Type keywords, \"phrases\", or <cr>-exclude</c>,\n"
            "then tap <cg>Search</c> to stream matching comments.\n"
            "<cy>Filter Box:</c> Drag anywhere inside to scroll, or tap cards:\n"
            "<co>Pages:</c> Tap - / + to scale scanned pages (5-200).\n"
            "<cy>User:</c> Tap to filter by name or ID (auto-fills name & cube).\n"
            "<cl>Time / Likes / Percent / Sort:</c> Tap cards to cycle presets,\n"
            "or tap <cr>Reset Filters</c> to clear all active filters.\n"
            "<cp>Bottom Buttons:</c> Open your <cy>Profile</c>, or toggle <cg>Play/Pause</c>\n"
            "for live auto-refresh (bypassing client cooldown).";

        auto* alert = FLAlertLayer::create(
            nullptr,
            "Comment Search Sidebar",
            body,
            "OK",
            nullptr,
            430.f,
            false,
            0.f,
            0.82f
        );
        alert->show();
    }

    void onOpenMyProfile(CCObject*) {
        auto* am = GJAccountManager::get();
        if (!am || am->m_accountID == 0) {
            Notification::create("Log in to view your profile", NotificationIcon::Info)->show();
            return;
        }
        if (auto* profile = ProfilePage::create(am->m_accountID, true)) {
            profile->show();
        }
    }

    void onRefreshComments(CCObject* sender) {
        if (!Mod::get()->getSettingValue<bool>("bypass-comment-cooldown")) {
            InfoLayer::onRefreshComments(sender);
            return;
        }

        using namespace std::chrono;
        double now = duration<double>(steady_clock::now().time_since_epoch()).count();
        if (now - m_fields->m_lastManualRefreshTime < 0.25) return;
        m_fields->m_lastManualRefreshTime = now;

        performForceRefresh(0);
    }

    CCNode* createWarmBrownCard(float width, float height, bool evenRow) {
        auto* card = CCNode::create();
        card->ignoreAnchorPointForPosition(false);
        card->setAnchorPoint({ 0.f, 0.f });
        card->setContentSize({ width, height });
        auto* bg = CCScale9Sprite::create("square02b_001.png");
        if (bg) {
            bg->setContentSize({ width, height });
            if (evenRow) {
                bg->setColor({ 161, 88, 44 });
            } else {
                bg->setColor({ 140, 74, 35 });
            }
            bg->setOpacity(245);
            bg->setPosition({ width * 0.5f, height * 0.5f });
            card->addChild(bg, 0);
        }
        return card;
    }

    void buildSidebarUI() {
        auto winSize = CCDirector::get()->getWinSize();
        float sidebarWidth = winSize.width >= 520.f ? 138.f : 120.f;
        float gap = 6.f;
        float leftPad = 6.f;
        float rightPad = 8.f;
        float availW = winSize.width - leftPad - sidebarWidth - gap - rightPad;
        float popupScale = std::clamp(availW / 470.f, 0.72f, 1.0f);
        float popupCenterX = leftPad + sidebarWidth + gap + availW * 0.5f;

        m_mainLayer->ignoreAnchorPointForPosition(false);
        m_mainLayer->setAnchorPoint({ 0.5f, 0.5f });
        m_mainLayer->setScale(popupScale);
        m_mainLayer->setPosition({ popupCenterX, winSize.height * 0.5f });

        float sidebarH = 282.f;
        auto* sidebar = CCNode::create();
        sidebar->setID("avs-comment-sidebar"_spr);
        sidebar->setContentSize({ sidebarWidth, sidebarH });
        sidebar->ignoreAnchorPointForPosition(false);
        sidebar->setAnchorPoint({ 0.5f, 0.5f });
        sidebar->setPosition({ leftPad + sidebarWidth * 0.5f, winSize.height * 0.5f });
        this->addChild(sidebar, 35);
        m_fields->m_sidebarRoot = sidebar;

        if (auto* panel = CCScale9Sprite::create("GJ_square01.png")) {
            panel->setID("avs-sidebar-bg"_spr);
            panel->setContentSize({ sidebarWidth, sidebarH });
            panel->setPosition({ sidebarWidth * 0.5f, sidebarH * 0.5f });
            sidebar->addChild(panel, 0);
        }

        auto* topMenu = CCMenu::create();
        topMenu->setID("avs-sidebar-top-menu"_spr);
        topMenu->setPosition({ 0.f, 0.f });
        sidebar->addChild(topMenu, 10);

        float topY = sidebarH - 22.f;
        if (auto* infoSpr = createSpriteOrFrame("info.png"_spr, "GJ_infoIcon_001.png", 17.f)) {
            auto* infoBtn = CCMenuItemSpriteExtra::create(
                infoSpr,
                this,
                menu_selector(AVSCommentSearchInfoLayer::onSearchInfoClicked)
            );
            infoBtn->setID("avs-comment-info-btn"_spr);
            infoBtn->setPosition({ 15.f, topY });
            topMenu->addChild(infoBtn);
        }

        float inputW = sidebarWidth - 62.f;
        auto* input = geode::TextInput::create(inputW / 0.76f, "Search...");
        input->setID("avs-comment-search-input"_spr);
        input->setScale(0.76f);
        input->setPosition({ sidebarWidth * 0.5f, topY });
        input->setCommonFilter(CommonFilter::Any);
        if (auto* bgSpr = input->getBGSprite()) {
            bgSpr->setColor({ 86, 44, 20 });
            bgSpr->setOpacity(245);
        }
        sidebar->addChild(input, 10);
        m_fields->m_searchInput = input;

        if (auto* searchSpr = createSpriteOrFrame("search-button.png"_spr, "GJ_searchBtn_001.png", 19.f)) {
            auto* searchBtn = CCMenuItemSpriteExtra::create(
                searchSpr,
                this,
                menu_selector(AVSCommentSearchInfoLayer::onSearchClicked)
            );
            searchBtn->setID("avs-comment-search-btn"_spr);
            searchBtn->setPosition({ sidebarWidth - 16.f, topY });
            topMenu->addChild(searchBtn);
        }

        auto* statusLbl = CCLabelBMFont::create("", "goldFont.fnt");
        statusLbl->setID("avs-comment-search-status"_spr);
        statusLbl->setScale(0.30f);
        statusLbl->setPosition({ sidebarWidth * 0.5f - 6.f, topY - 17.f });
        statusLbl->setVisible(false);
        sidebar->addChild(statusLbl, 10);
        m_fields->m_statusLabel = statusLbl;

        if (auto* clearSpr = createSpriteOrFrame("GJ_deleteIcon_001.png", "GJ_deleteIcon_001.png", 12.f)) {
            auto* clearBtn = CCMenuItemSpriteExtra::create(
                clearSpr,
                this,
                menu_selector(AVSCommentSearchInfoLayer::onClearSearchClicked)
            );
            clearBtn->setID("avs-comment-clear-btn"_spr);
            clearBtn->setPosition({ sidebarWidth - 14.f, topY - 17.f });
            clearBtn->setVisible(false);
            topMenu->addChild(clearBtn);
            m_fields->m_clearBtn = clearBtn;
        }

        float scrollW = sidebarWidth - 14.f;
        float scrollH = 186.f;
        float scrollX = 7.f;
        float scrollY = 44.f;

        if (auto* inset = CCScale9Sprite::create("square02b_001.png")) {
            inset->setID("avs-filter-box-bg"_spr);
            inset->setContentSize({ scrollW, scrollH });
            inset->setColor({ 102, 54, 26 });
            inset->setOpacity(245);
            inset->setPosition({ sidebarWidth * 0.5f, scrollY + scrollH * 0.5f });
            sidebar->addChild(inset, 2);
        }

        auto* clipContainer = CCNode::create();
        clipContainer->setID("avs-filter-clip-container"_spr);
        clipContainer->ignoreAnchorPointForPosition(false);
        clipContainer->setAnchorPoint({ 0.f, 0.f });
        clipContainer->setContentSize({ scrollW, scrollH });
        clipContainer->setPosition({ scrollX, scrollY });
        sidebar->addChild(clipContainer, 5);

        auto* scrollLayer = geode::ScrollLayer::create({ scrollW, scrollH }, true, true);
        scrollLayer->setID("avs-filter-scroll"_spr);
        scrollLayer->ignoreAnchorPointForPosition(true);
        scrollLayer->setAnchorPoint({ 0.f, 0.f });
        scrollLayer->setPosition({ 0.f, 0.f });
        scrollLayer->m_cutContent = true;
        clipContainer->addChild(scrollLayer, 1);

        scrollLayer->m_contentLayer->ignoreAnchorPointForPosition(true);
        scrollLayer->m_contentLayer->setAnchorPoint({ 0.f, 0.f });

        auto* tapLayer = SidebarTapLayer::create(clipContainer, scrollLayer->m_contentLayer);
        tapLayer->setID("avs-filter-tap-layer"_spr);
        clipContainer->addChild(tapLayer, 2);
        m_fields->m_tapLayer = tapLayer;

        m_fields->m_pagesSetting = getConfiguredMaxPages();

        float cardW = scrollW - 8.f;
        float cardGap = 4.f;
        struct CardSpec {
            float height;
            CCNode* node;
        };
        std::vector<CardSpec> cards;
        int rowIndex = 0;

        {
            float h = 32.f;
            auto* card = createWarmBrownCard(cardW, h, (rowIndex++ % 2) == 0);
            auto* title = CCLabelBMFont::create("Pages", "goldFont.fnt");
            title->setScale(0.31f);
            title->setAnchorPoint({ 0.f, 0.5f });
            title->setPosition({ 6.f, h - 9.f });
            card->addChild(title);

            auto* minusSpr = ButtonSprite::create("-", "bigFont.fnt", "GJ_button_04.png", 0.5f);
            minusSpr->setScale(0.36f);
            minusSpr->setPosition({ cardW - 50.f, 10.f });
            card->addChild(minusSpr, 3);

            auto* minusHit = CCNode::create();
            minusHit->setContentSize({ 20.f, 20.f });
            minusHit->setAnchorPoint({ 0.5f, 0.5f });
            minusHit->setPosition({ cardW - 50.f, 10.f });
            card->addChild(minusHit);
            tapLayer->m_hits.push_back({ minusHit, [this]() { this->stepPagesSetting(-1); } });

            auto* valLbl = CCLabelBMFont::create("", "bigFont.fnt");
            valLbl->setScale(0.28f);
            valLbl->setPosition({ cardW - 31.f, 10.f });
            card->addChild(valLbl, 3);
            m_fields->m_pagesValueLabel = valLbl;

            auto* plusSpr = ButtonSprite::create("+", "bigFont.fnt", "GJ_button_01.png", 0.5f);
            plusSpr->setScale(0.36f);
            plusSpr->setPosition({ cardW - 12.f, 10.f });
            card->addChild(plusSpr, 3);

            auto* plusHit = CCNode::create();
            plusHit->setContentSize({ 20.f, 20.f });
            plusHit->setAnchorPoint({ 0.5f, 0.5f });
            plusHit->setPosition({ cardW - 12.f, 10.f });
            card->addChild(plusHit);
            tapLayer->m_hits.push_back({ plusHit, [this]() { this->stepPagesSetting(1); } });

            cards.push_back({ h, card });
        }

        {
            float h = 34.f;
            auto* card = createWarmBrownCard(cardW, h, (rowIndex++ % 2) == 0);
            auto* title = CCLabelBMFont::create("User", "goldFont.fnt");
            title->setScale(0.31f);
            title->setAnchorPoint({ 0.f, 0.5f });
            title->setPosition({ 6.f, h - 9.f });
            card->addChild(title);

            auto* cube = SimplePlayer::create(1);
            cube->setScale(0.36f);
            cube->setPosition({ 13.f, 10.f });
            cube->setVisible(false);
            card->addChild(cube, 3);
            m_fields->m_userCubePreview = cube;

            auto* nameLbl = CCLabelBMFont::create("Any (tap to set)", "bigFont.fnt");
            nameLbl->setScale(0.25f);
            nameLbl->setColor({ 255, 232, 200 });
            nameLbl->setAnchorPoint({ 0.f, 0.5f });
            nameLbl->setPosition({ 6.f, 10.f });
            nameLbl->limitLabelWidth(cardW - 14.f, 0.25f, 0.1f);
            card->addChild(nameLbl, 3);
            m_fields->m_userPreviewLabel = nameLbl;

            tapLayer->m_hits.push_back({ card, [this]() { this->focusUserFilterInput(); } });
            cards.push_back({ h, card });
        }

        auto addCycleCard = [&](char const* labelText, CCLabelBMFont*& outVal, std::function<void()> onTap) {
            float h = 26.f;
            auto* card = createWarmBrownCard(cardW, h, (rowIndex++ % 2) == 0);

            auto* title = CCLabelBMFont::create(labelText, "goldFont.fnt");
            title->setScale(0.31f);
            title->setAnchorPoint({ 0.f, 0.5f });
            title->setPosition({ 6.f, h * 0.5f });
            card->addChild(title);

            auto* valLbl = CCLabelBMFont::create("Any", "bigFont.fnt");
            valLbl->setScale(0.26f);
            valLbl->setColor({ 165, 255, 165 });
            valLbl->setAnchorPoint({ 1.f, 0.5f });
            valLbl->setPosition({ cardW - 6.f, h * 0.5f });
            card->addChild(valLbl);
            outVal = valLbl;

            tapLayer->m_hits.push_back({ card, std::move(onTap) });
            cards.push_back({ h, card });
        };

        CCLabelBMFont* timeVal = nullptr;
        addCycleCard("Time", timeVal, [this]() { this->cycleTimeFilter(); });
        m_fields->m_timeValueLabel = timeVal;

        CCLabelBMFont* likesVal = nullptr;
        addCycleCard("Likes", likesVal, [this]() { this->cycleLikesFilter(); });
        m_fields->m_likesValueLabel = likesVal;

        CCLabelBMFont* pctVal = nullptr;
        addCycleCard("Percent", pctVal, [this]() { this->cyclePercentFilter(); });
        m_fields->m_percentValueLabel = pctVal;

        CCLabelBMFont* sortVal = nullptr;
        addCycleCard("Sort", sortVal, [this]() { this->cycleSortFilter(); });
        m_fields->m_sortValueLabel = sortVal;

        {
            float h = 26.f;
            auto* card = createWarmBrownCard(cardW, h, (rowIndex++ % 2) == 0);
            auto* resetSpr = ButtonSprite::create("Reset Filters", "goldFont.fnt", "GJ_button_06.png", 0.6f);
            resetSpr->setScale(0.42f);
            resetSpr->setPosition({ cardW * 0.5f, h * 0.5f });
            card->addChild(resetSpr, 3);

            tapLayer->m_hits.push_back({ card, [this]() { this->resetAllFiltersAndSearch(); } });
            cards.push_back({ h, card });
        }

        float totalH = cardGap;
        for (auto const& c : cards) {
            totalH += c.height + cardGap;
        }
        float contentH = std::max(scrollH, totalH);
        scrollLayer->m_contentLayer->setContentSize({ scrollW, contentH });

        float curY = contentH - cardGap;
        for (auto const& c : cards) {
            curY -= c.height;
            c.node->setPosition({ 4.f, curY });
            scrollLayer->m_contentLayer->addChild(c.node);
            curY -= cardGap;
        }
        scrollLayer->m_contentLayer->setPosition({ 0.f, scrollH - contentH });
        scrollLayer->moveToTop();
        syncFilterCellLabels();

        auto* bottomMenu = CCMenu::create();
        bottomMenu->setID("avs-sidebar-bottom-menu"_spr);
        bottomMenu->setPosition({ 0.f, 0.f });
        sidebar->addChild(bottomMenu, 10);

        float bottomY = 23.f;
        if (auto* profSpr = createSpriteOrFrame("profile.png"_spr, "GJ_profileButton_001.png", 32.f)) {
            auto* profBtn = CCMenuItemSpriteExtra::create(
                profSpr,
                this,
                menu_selector(AVSCommentSearchInfoLayer::onOpenMyProfile)
            );
            profBtn->setID("avs-profile-side-btn"_spr);
            profBtn->setPosition({ sidebarWidth * 0.5f - 24.f, bottomY });
            bottomMenu->addChild(profBtn);
        }

        float autoX = sidebarWidth * 0.5f + 24.f;
        if (auto* playSpr = createSpriteOrFrame("play.png"_spr, "GJ_playBtn2_001.png", 30.f)) {
            auto* playBtn = CCMenuItemSpriteExtra::create(
                playSpr,
                this,
                menu_selector(AVSCommentSearchInfoLayer::onToggleAutoRefresh)
            );
            playBtn->setID("avs-auto-refresh-play-btn"_spr);
            playBtn->setPosition({ autoX, bottomY });
            bottomMenu->addChild(playBtn);
            m_fields->m_autoPlayBtn = playBtn;
        }

        if (auto* pauseSpr = createPauseButtonVisual(30.f)) {
            auto* pauseBtn = CCMenuItemSpriteExtra::create(
                pauseSpr,
                this,
                menu_selector(AVSCommentSearchInfoLayer::onToggleAutoRefresh)
            );
            pauseBtn->setID("avs-auto-refresh-pause-btn"_spr);
            pauseBtn->setPosition({ autoX, bottomY });
            pauseBtn->setVisible(false);
            pauseBtn->setEnabled(false);
            bottomMenu->addChild(pauseBtn);
            m_fields->m_autoPauseBtn = pauseBtn;
        }
    }

    bool init(GJGameLevel* level, GJUserScore* score, GJLevelList* list, GJEditorSoundConfig* config) {
        if (!InfoLayer::init(level, score, list, config)) return false;

        if (!Mod::get()->getSettingValue<bool>("enable-comment-search")) return true;
        if (!m_mainLayer) return true;

        buildSidebarUI();
        return true;
    }

    void loadCommentsFinished(CCArray* comments, char const* key) {
        if (comments) {
            for (auto* c : CCArrayExt<GJComment*>(comments)) {
                if (c) UserLookupCache::get().rememberComment(c);
            }
        }

        if (m_fields->m_autoRefreshing) {
            m_fields->m_autoRefreshErrors = 0;
        }

        if (!m_fields->m_searching) {
            InfoLayer::loadCommentsFinished(comments, key);
            return;
        }

        if (!this->isCorrect(key)) return;

        using namespace std::chrono;
        double now = duration<double>(steady_clock::now().time_since_epoch()).count();
        bool wasCached = (now - m_fields->m_pageRequestTime) < 0.025;

        m_fields->m_consecutiveErrors = 0;
        ++m_fields->m_pagesScanned;

        if (!m_fields->m_resolvedUser && !m_fields->m_activeQuery.userFilter.empty()) {
            if (auto found = UserLookupCache::get().find(m_fields->m_activeQuery.userFilter)) {
                rewriteUserIdToUsername(*found);
                updateResolvedUserUI(*found);
            }
        }

        if (!m_fields->m_matches) {
            m_fields->m_matches = CCArray::create();
        }

        size_t incomingCount = comments ? comments->count() : 0;
        if (comments) {
            for (auto* c : CCArrayExt<GJComment*>(comments)) {
                if (!c) continue;
                if (BlockedUsersTracker::get().isCommentBlocked(c)) continue;
                if (m_fields->m_activeQuery.matches(c, m_fields->m_resolvedUser)) {
                    m_fields->m_matches->addObject(c);
                }
            }
        }

        this->setupCommentsBrowser(m_fields->m_matches);

        if (m_loadingCircle) m_loadingCircle->setVisible(false);
        if (m_noComments) m_noComments->setVisible(m_fields->m_matches->count() == 0);

        if (incomingCount == 0 || m_fields->m_currentSearchPage >= m_fields->m_maxSearchPage) {
            stopSearchStream(false);
            updateStatusText(fmt::format("Done: {} hits ({}p)", m_fields->m_matches->count(), m_fields->m_pagesScanned));
            return;
        }

        ++m_fields->m_currentSearchPage;
        updateStatusText(fmt::format("p.{} ({} hits)", m_fields->m_currentSearchPage + 1, m_fields->m_matches->count()));

        float nextDelay = wasCached ? 0.03f : kStreamDelaySec;
        scheduleNextStreamPage(nextDelay);
    }

    void loadCommentsFailed(char const* key) {
        if (m_fields->m_autoRefreshing && this->isCorrect(key)) {
            if (m_loadingCircle) m_loadingCircle->setVisible(false);
            ++m_fields->m_autoRefreshErrors;
            if (m_fields->m_autoRefreshErrors >= 2) {
                setAutoRefreshActive(false);
                updateStatusText("Paused (rate limit)");
            }
            return;
        }

        if (!m_fields->m_searching) {
            InfoLayer::loadCommentsFailed(key);
            return;
        }

        if (!this->isCorrect(key)) return;

        ++m_fields->m_consecutiveErrors;
        if (m_loadingCircle) m_loadingCircle->setVisible(false);

        if (m_fields->m_consecutiveErrors >= 2) {
            size_t count = m_fields->m_matches ? m_fields->m_matches->count() : 0;
            stopSearchStream(false);
            updateStatusText(fmt::format("Rate limited ({} hits)", count));
            return;
        }

        updateStatusText("Rate limit pause...");
        scheduleNextStreamPage(kRateLimitBackoffSec);
    }

    void onExit() {
        this->unschedule(schedule_selector(AVSCommentSearchInfoLayer::onStreamStep));
        this->unschedule(schedule_selector(AVSCommentSearchInfoLayer::onAutoRefreshTick));
        m_fields->m_searching = false;
        m_fields->m_autoRefreshing = false;

        auto& listeners = UserLookupCache::get().pendingListeners;
        listeners.erase(
            std::remove_if(listeners.begin(), listeners.end(), [this](auto const& pair) {
                return pair.second == this;
            }),
            listeners.end()
        );

        InfoLayer::onExit();
    }
};

class $modify(AVSCommentUserLookupGLM, GameLevelManager) {
    void onGetUsersCompleted(std::string response, std::string tag) {
        GameLevelManager::onGetUsersCompleted(response, tag);
        parseUserListResponse(response);

        auto& listeners = UserLookupCache::get().pendingListeners;
        auto* scene = CCDirector::get()->getRunningScene();
        for (auto it = listeners.begin(); it != listeners.end();) {
            auto* layer = it->second;
            bool alive = false;
            if (scene && layer) {
                for (auto* child : CCArrayExt<CCNode*>(scene->getChildren())) {
                    if (child == layer) {
                        alive = true;
                        break;
                    }
                }
            }
            if (alive) {
                static_cast<AVSCommentSearchInfoLayer*>(layer)->onUserLookupResolved(it->first);
                if (UserLookupCache::get().find(it->first)) {
                    it = listeners.erase(it);
                    continue;
                }
            } else {
                it = listeners.erase(it);
                continue;
            }
            ++it;
        }
    }

    void onGetGJUserInfoCompleted(std::string response, std::string tag) {
        GameLevelManager::onGetGJUserInfoCompleted(response, tag);
        parseUserListResponse(response);
    }
};
