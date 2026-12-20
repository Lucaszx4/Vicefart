#pragma once
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <windows.h>
#include "config.h"
#include "preview_cache.h"
#include "types.h"
#include "ui_types.h"

namespace vf {

struct HudSnapshot {
    float fps = 0.0f;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float heading = 0.0f;
    float speedMph = 0.0f;
    bool inVehicle = false;
    int wantedLevel = 0;
    int64_t walletCash = -1;
    bool noclipActive = false;
    bool godActive = false;
    std::string buildName;
};

struct SidebarEntry {
    std::string group;   // "CORE", "WORLD", "UTILITY"
    std::string label;
    std::string pageId;
};

class UiRenderer {
public:
    explicit UiRenderer(ConfigManager& cfg);

    void registerPage(MenuPage page);
    void clearPages();
    MenuPage* findPage(const std::string& id);

    void setRootPage(const std::string& id);
    void openPage(const std::string& id);
    void switchSection(const std::string& pageId);  // Replaces stack with home -> pageId (Wide sidebar)
    void goBack();
    void toggleOpen();
    bool isOpen() const { return open_; }
    void setOpen(bool o) { open_ = o; }

    void showWelcome(bool show) { welcomeOpen_ = show; }
    bool isWelcomeOpen() const { return welcomeOpen_; }

    void pushToast(const std::string& title, const std::string& body,
                   ToastKind kind = ToastKind::Info, float duration = 3.6f);

    // Search query state (shared with dynamic search page)
    const std::string& searchQuery() const { return searchQuery_; }
    void setSearchQuery(const std::string& q);
    bool isTypingSearch() const { return typingSearch_ || promptOpen_; }
    bool isTextPromptOpen() const { return promptOpen_; }
    void setSearchChangedCallback(std::function<void(const std::string&)> cb) {
        onSearchChanged_ = std::move(cb);
    }

    // Deferred page rebuild (safe to call from inside an onAction/onToggle callback on that page)
    void requestPageRebuild(const std::string& pageId);

    // Reusable text input modal (supports typing, Backspace, Ctrl+V paste, Enter, Esc)
    void openTextPrompt(const std::string& title, const std::string& initial,
                        std::function<void(const std::string&)> onSubmit, int maxLen = 48);

    // Favorites (pageId|label) persisted in favorites.ini
    void loadFavorites();
    void saveFavorites() const;
    bool isFavorite(const std::string& pageId, const std::string& label) const;
    void toggleFavorite(const std::string& pageId, const std::string& label);
    const std::vector<std::pair<std::string, std::string>>& favorites() const { return favorites_; }

    // Input entrypoints: enqueueKey is safe from ANY thread (keyboardHandler);
    // update() drains queued keys ON the script fiber so menu callbacks can call natives!
    void enqueueKeyEvent(DWORD key, bool isDown, bool isRepeat);
    void update(float dt, const HudSnapshot& hud);
    uint32_t currentBlockMask() const;
    void render(const HudSnapshot& hud);
    void onUnload();

    void setCleanMode(bool on) { cleanMode_ = on; }
    bool cleanMode() const { return cleanMode_; }
    void applyCaptureAffinity();

    // Current page & catalog helpers
    MenuPage* currentPage();
    const std::unordered_map<std::string, MenuPage>& pages() const { return pages_; }
    std::string breadcrumbText() const;
    int activeToggleCount() const;

private:
    void initSidebar();
    void onKeyEvent(DWORD key, bool isDown, bool isRepeat);
    void handleWelcomeKey(DWORD vk);
    void handleNavUp();
    void handleNavDown();
    void handleNavLeft(bool fast);
    void handleNavRight(bool fast);
    void handleCycleSection(int delta);
    void handleActivate();
    void handleBack();
    void handleSearchChar(DWORD vk);
    void handlePromptKey(DWORD vk);
    void flushPendingRebuilds();
    void handleMouse(float dt);
    void handleWelcomeMouse(float mx, float my, bool click);
    void handleGamepad(float dt);

    void clampSelection(MenuPage& p);
    void updateScrollTarget(MenuPage& p);
    std::string activeSidebarPageId() const;
    std::string activeSidebarGroup() const;

    // Rendering helpers
    void drawWideFrame(float alpha, const Theme& t);
    void drawCompactFrame(float alpha, const Theme& t);
    void drawHeaderBar(float x, float y, float w, float h, float scale, float alpha, const Theme& t);
    void drawLogoEmblem(float cx, float cy, float size, float alpha, const Theme& t);
    void drawRow(const MenuItem& item, int idx, float x, float y, float w, float h,
                 float scale, bool selected, float selMix, float alpha, const Theme& t);
    void drawWrappedText(const std::string& text, float x, float y, float maxW,
                         float size, float lineStep, uint32_t color, int maxLines);
    void drawWelcomeOverlay(float alpha, const Theme& t);
    void drawTextPrompt(const Theme& t);
    void drawToasts(float dt, const Theme& t);
    void drawHudPill(const HudSnapshot& hud, const Theme& t);
    void drawFooter(float x, float y, float w, float h, float scale, float alpha, bool wide, const Theme& t);
    void drawBoxOutline(float x, float y, float w, float h, float thick, uint32_t col);
    void drawGradientH(float x, float y, float w, float h, uint32_t left, uint32_t right, int steps);
    void drawGradientV(float x, float y, float w, float h, uint32_t top, uint32_t bot, int steps);
    float textWidthCached(const std::string& s, float size, int font);
    void updateMouseGuard();

    ConfigManager& cfg_;
    PreviewCache previews_;
    std::unordered_map<std::string, MenuPage> pages_;
    std::vector<SidebarEntry> sidebar_;
    std::vector<std::string> navStack_;
    std::string rootPageId_ = "home";

    bool open_ = false;
    bool welcomeOpen_ = false;
    float openAnim_ = 0.0f;       // 0 closed -> 1 open
    float welcomeAnim_ = 0.0f;
    float selVisualY_ = 0.0f;
    bool selVisualInit_ = false;
    float sidebarSelY_ = 0.0f;
    bool sidebarSelInit_ = false;
    float pageAnim_ = 1.0f;       // Smooth fade/slide on section/subpage switch
    float previewAnim_ = 1.0f;    // Smooth fade when preview item changes
    std::string lastPreviewKey_;
    float animClock_ = 0.0f;
    double nowSec_ = 0.0;

    // Animated toggle & slider states keyed by "pageId:idx"
    std::unordered_map<std::string, float> toggleAnims_;
    std::unordered_map<std::string, float> sliderAnims_;

    // Toasts (mutex-guarded so worker fiber can push notifications safely)
    std::mutex toastMtx_;
    std::vector<Toast> toasts_;

    // Thread-safe keyboard event queue (drained inside script fiber)
    struct PendingKey { DWORD key; bool isDown; bool isRepeat; };
    std::mutex keyMtx_;
    std::vector<PendingKey> pendingKeys_;

    bool cleanMode_ = false;
    double nextAffinityCheck_ = 0.0;

    // Deferred page rebuilds
    std::vector<std::string> pendingRebuilds_;

    // Text input modal
    bool promptOpen_ = false;
    std::string promptTitle_;
    std::string promptText_;
    int promptMaxLen_ = 48;
    std::function<void(const std::string&)> promptCb_;

    // Favorites (pageId, label)
    std::vector<std::pair<std::string, std::string>> favorites_;

    // Search typing
    bool typingSearch_ = false;
    std::string searchQuery_;
    std::function<void(const std::string&)> onSearchChanged_;

    // Input tracking
    bool lastInputPad_ = false;
    int32_t prevWheel_ = 0;
    bool wheelInit_ = false;
    bool prevMouseDown_ = false;
    bool mouseInside_ = false;
    bool mouseRawInit_ = false;
    float mouseX_ = 0.5f, mouseY_ = 0.5f;
    bool draggingHeader_ = false;
    bool draggingResize_ = false;
    float dragOffsetX_ = 0.0f;
    float dragOffsetY_ = 0.0f;
    float resizeStartX_ = 0.0f;
    float resizeStartW_ = 0.0f;
    int draggingSliderIdx_ = -1;
    int hoveredSidebarIdx_ = -1;
    int hoveredRowIdx_ = -1;
    float lastDt_ = 0.016f;
    float frameMsSmooth_ = 16.6f;

    // Gamepad repeat timers
    WORD prevPadButtons_ = 0;
    float padRepeatTimer_ = 0.0f;
    WORD padHeldDir_ = 0;
    bool padComboLatched_ = false;

    // Layout cache (for mouse hit-testing)
    float lastX_ = 0.0f, lastY_ = 0.0f, lastW_ = 0.0f, lastH_ = 0.0f;
    float lastHeaderH_ = 0.0f;
    float lastModeBtnX_ = 0.0f, lastModeBtnW_ = 0.0f;
    float lastCloseBtnX_ = 0.0f, lastCloseBtnW_ = 0.0f;
    float lastSidebarX_ = 0.0f, lastSidebarW_ = 0.0f, lastSidebarY0_ = 0.0f;
    struct SidebarHit { float y, h; std::string pageId; };
    std::vector<SidebarHit> sidebarHits_;

    float lastListX_ = 0.0f, lastListY_ = 0.0f, lastListW_ = 0.0f, lastRowH_ = 0.0f;
    float lastSliderX_ = 0.0f, lastSliderW_ = 0.0f;
    int lastVisibleCount_ = 0;
    int lastFirstIdx_ = 0;

    // Welcome modal hit rects
    struct RectF { float x = 0, y = 0, w = 0, h = 0; };
    RectF welWideBtn_{}, welCompactBtn_{}, welPreviewBtn_{}, welHudBtn_{}, welAnimBtn_{}, welStartBtn_{};

    // Memoized DirectWrite text width cache (cuts 40+ text layout calls per frame!)
    std::unordered_map<std::string, float> textWidthCache_;
    float cachedAspect_ = 0.0f;
};

}  // namespace vf
