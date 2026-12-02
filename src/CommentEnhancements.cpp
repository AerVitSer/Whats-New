#include <Geode/Geode.hpp>
#include <Geode/modify/InfoLayer.hpp>
#include <Geode/modify/GameLevelManager.hpp>
#include <Geode/utils/NodeIDs.hpp>
#include <algorithm>
#include <cctype>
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
    constexpr float kRateLimitBackoffSec = 2.2f;
    constexpr int kDefaultMaxSearchPages = 25;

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
        int endPage = kDefaultMaxSearchPages - 1;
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

        static ParsedCommentQuery parse(std::string const& input) {
            ParsedCommentQuery q;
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
                        auto p2 = geode::utils::numFromString<int>(val.substr(dots + 2)).unwrapOr(kDefaultMaxSearchPages);
                        q.startPage = std::max(0, p1 - 1);
                        q.endPage = std::clamp(p2 - 1, q.startPage, 199);
                    } else if (auto count = geode::utils::numFromString<int>(val)) {
                        q.startPage = 0;
                        q.endPage = std::clamp(count.unwrap() - 1, 0, 199);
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

    CCNode* createButtonIcon(char const* spriteName, char const* fallbackFrame, float maxDim) {
        CCSprite* spr = CCSprite::create(spriteName);
        if (!spr) {
            spr = CCSprite::createWithSpriteFrameName(fallbackFrame);
        }
        if (!spr) return nullptr;
        geode::cocos::limitNodeSize(spr, { maxDim, maxDim }, 1.f, 0.05f);
        return spr;
    }
}

class $modify(AVSCommentSearchInfoLayer, InfoLayer) {
    struct Fields {
        Ref<geode::TextInput> m_searchInput;
        Ref<CCLabelBMFont> m_statusLabel;
        Ref<CCMenuItemSpriteExtra> m_clearBtn;
        Ref<SimplePlayer> m_userCubePreview;
        Ref<CCLabelBMFont> m_userPreviewLabel;
        Ref<CCArray> m_matches;

        bool m_searching = false;
        bool m_streamPaused = false;
        int m_currentSearchPage = 0;
        int m_maxSearchPage = kDefaultMaxSearchPages - 1;
        int m_pagesScanned = 0;
        int m_consecutiveErrors = 0;
        std::string m_pendingLookupQuery;
        ParsedCommentQuery m_activeQuery;
        std::optional<ResolvedUserInfo> m_resolvedUser;
    };

    static void onModify(auto& self) {
        (void)self.setHookPriorityAfterPost("InfoLayer::init", "geode.node-ids");
    }

    void updateStatusText(std::string const& text) {
        if (!m_fields->m_statusLabel) return;
        m_fields->m_statusLabel->setString(text.c_str());
        m_fields->m_statusLabel->setVisible(!text.empty());
    }

    void updateResolvedUserUI(std::optional<ResolvedUserInfo> const& info) {
        m_fields->m_resolvedUser = info;
        if (!m_fields->m_userCubePreview || !m_fields->m_userPreviewLabel) return;

        if (!info || info->userName.empty()) {
            m_fields->m_userCubePreview->setVisible(false);
            m_fields->m_userPreviewLabel->setVisible(false);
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
        m_fields->m_userPreviewLabel->limitLabelWidth(64.f, 0.32f, 0.1f);
        m_fields->m_userPreviewLabel->setVisible(true);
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
            m_fields->m_activeQuery = ParsedCommentQuery::parse(rebuilt);
        }
    }

    void onUserLookupResolved(std::string const& query) {
        auto found = UserLookupCache::get().find(query);
        if (!found) return;
        rewriteUserIdToUsername(*found);
        updateResolvedUserUI(*found);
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
            updateStatusText(fmt::format("Done: {} matches ({}p)", count, m_fields->m_pagesScanned));
            return;
        }

        this->loadPage(m_fields->m_currentSearchPage, true);
    }

    void scheduleNextStreamPage(float delaySec) {
        this->unschedule(schedule_selector(AVSCommentSearchInfoLayer::onStreamStep));
        this->scheduleOnce(schedule_selector(AVSCommentSearchInfoLayer::onStreamStep), delaySec);
    }

    bool isPageLikelyCached(int page) {
        auto* glm = GameLevelManager::sharedState();
        if (!glm) return false;
        auto* gm = GameManager::sharedState();
        if (!gm) return false;
        int keyId = this->getID();
        auto key = glm->getCommentKey(keyId, page, m_itemCount, gm->getGameVariable("0069"), m_mode);
        return glm->getStoredLevelComments(key.c_str()) != nullptr;
    }

    void onSearchClicked(CCObject*) {
        if (!m_fields->m_searchInput) return;
        auto raw = m_fields->m_searchInput->getString();
        if (raw.empty()) {
            stopSearchStream(true);
            updateResolvedUserUI(std::nullopt);
            return;
        }

        m_fields->m_activeQuery = ParsedCommentQuery::parse(raw);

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

    void onClearSearchClicked(CCObject*) {
        if (m_fields->m_searchInput) {
            m_fields->m_searchInput->setString("", false);
        }
        updateResolvedUserUI(std::nullopt);
        stopSearchStream(true);
    }

    void onSearchInfoClicked(CCObject*) {
        std::string body =
            "<cg>Search Terms:</c> type words to match\n"
            "\"exact phrase\"  |  <cr>-exclude</c> word\n"
            "<cy>user:</c><cl>name</c> or <cy>user:</c><cl>ID</c> (auto-fills name & cube)\n"
            "<cl>time:</c>7d  |  <cl>time:</c>1d..30d  |  <cl>after:</c>12h  |  <cl>before:</c>1y\n"
            "<cg>likes:</c>>10  |  <cg>likes:</c>5..50  |  <cg>likes:</c><0\n"
            "<cp>percent:</c>50..100  |  <cp>has:percent</c>\n"
            "<co>pages:</c>1..25  |  <co>sort:</c>likes / recent";

        auto* alert = FLAlertLayer::create(
            "Comment Search Filters",
            body,
            "OK"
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

    bool init(GJGameLevel* level, GJUserScore* score, GJLevelList* list, GJEditorSoundConfig* config) {
        if (!InfoLayer::init(level, score, list, config)) return false;

        if (!Mod::get()->getSettingValue<bool>("enable-comment-search")) return true;
        if (!m_mainLayer) return true;

        auto winSize = CCDirector::get()->getWinSize();

        if (!m_mainLayer->getChildByID("avs-profile-side-menu"_spr)) {
            auto* profileMenu = CCMenu::create();
            profileMenu->setID("avs-profile-side-menu"_spr);
            profileMenu->setPosition({ winSize.width / 2.f + 204.f, winSize.height / 2.f - 58.f });
            m_mainLayer->addChild(profileMenu, 25);

            if (auto* profSpr = CCSprite::createWithSpriteFrameName("GJ_profileBtn_001.png")) {
                geode::cocos::limitNodeSize(profSpr, { 34.f, 34.f }, 1.f, 0.05f);
                auto* profBtn = CCMenuItemSpriteExtra::create(
                    profSpr,
                    this,
                    menu_selector(AVSCommentSearchInfoLayer::onOpenMyProfile)
                );
                profBtn->setID("avs-profile-side-btn"_spr);
                profileMenu->addChild(profBtn);
            }
        }

        if (!m_mainLayer->getChildByID("avs-comment-search-root"_spr)) {
            auto* root = CCNode::create();
            root->setID("avs-comment-search-root"_spr);
            root->setPosition({ winSize.width / 2.f, winSize.height / 2.f - 134.f });
            m_mainLayer->addChild(root, 30);

            auto* input = geode::TextInput::create(168.f, "Search comments...");
            input->setID("avs-comment-search-input"_spr);
            input->setScale(0.84f);
            input->setPosition({ -54.f, 0.f });
            input->setCommonFilter(CommonFilter::Any);
            root->addChild(input);
            m_fields->m_searchInput = input;

            auto* cube = SimplePlayer::create(1);
            cube->setID("avs-comment-user-cube"_spr);
            cube->setScale(0.46f);
            cube->setPosition({ -144.f, 2.f });
            cube->setVisible(false);
            root->addChild(cube, 5);
            m_fields->m_userCubePreview = cube;

            auto* cubeName = CCLabelBMFont::create("", "goldFont.fnt");
            cubeName->setID("avs-comment-user-name"_spr);
            cubeName->setScale(0.30f);
            cubeName->setPosition({ -144.f, -9.f });
            cubeName->setVisible(false);
            root->addChild(cubeName, 5);
            m_fields->m_userPreviewLabel = cubeName;

            auto* btnMenu = CCMenu::create();
            btnMenu->setID("avs-comment-search-menu"_spr);
            btnMenu->setPosition({ 0.f, 0.f });
            root->addChild(btnMenu, 10);

            if (auto* searchSpr = createButtonIcon("search-button.png"_spr, "GJ_searchBtn_001.png", 20.f)) {
                auto* searchBtn = CCMenuItemSpriteExtra::create(
                    searchSpr,
                    this,
                    menu_selector(AVSCommentSearchInfoLayer::onSearchClicked)
                );
                searchBtn->setID("avs-comment-search-btn"_spr);
                searchBtn->setPosition({ 28.f, 0.f });
                btnMenu->addChild(searchBtn);
            }

            if (auto* clearSpr = createButtonIcon("GJ_deleteIcon_001.png", "GJ_deleteIcon_001.png", 16.f)) {
                auto* clearBtn = CCMenuItemSpriteExtra::create(
                    clearSpr,
                    this,
                    menu_selector(AVSCommentSearchInfoLayer::onClearSearchClicked)
                );
                clearBtn->setID("avs-comment-clear-btn"_spr);
                clearBtn->setPosition({ 50.f, 0.f });
                clearBtn->setVisible(false);
                btnMenu->addChild(clearBtn);
                m_fields->m_clearBtn = clearBtn;
            }

            if (auto* infoSpr = createButtonIcon("info.png"_spr, "GJ_infoIcon_001.png", 18.f)) {
                auto* infoBtn = CCMenuItemSpriteExtra::create(
                    infoSpr,
                    this,
                    menu_selector(AVSCommentSearchInfoLayer::onSearchInfoClicked)
                );
                infoBtn->setID("avs-comment-info-btn"_spr);
                infoBtn->setPosition({ 72.f, 0.f });
                btnMenu->addChild(infoBtn);
            }

            auto* statusLbl = CCLabelBMFont::create("", "goldFont.fnt");
            statusLbl->setID("avs-comment-search-status"_spr);
            statusLbl->setScale(0.36f);
            statusLbl->setPosition({ -54.f, 15.f });
            statusLbl->setVisible(false);
            root->addChild(statusLbl, 10);
            m_fields->m_statusLabel = statusLbl;
        }

        return true;
    }

    void loadCommentsFinished(CCArray* comments, char const* key) {
        if (comments) {
            for (auto* c : CCArrayExt<GJComment*>(comments)) {
                if (c) UserLookupCache::get().rememberComment(c);
            }
        }

        if (!m_fields->m_searching) {
            InfoLayer::loadCommentsFinished(comments, key);
            return;
        }

        if (!this->isCorrect(key)) return;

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
            updateStatusText(fmt::format("Done: {} matches ({}p)", m_fields->m_matches->count(), m_fields->m_pagesScanned));
            return;
        }

        ++m_fields->m_currentSearchPage;
        updateStatusText(fmt::format("Scanning p.{} ({} hits)", m_fields->m_currentSearchPage + 1, m_fields->m_matches->count()));

        float nextDelay = isPageLikelyCached(m_fields->m_currentSearchPage) ? 0.03f : kStreamDelaySec;
        scheduleNextStreamPage(nextDelay);
    }

    void loadCommentsFailed(char const* key) {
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
        m_fields->m_searching = false;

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