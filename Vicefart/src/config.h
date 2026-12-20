#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "ui_types.h"

namespace vf {

struct MenuConfig {
    // Placement & sizing (fractions of window) — defaults to floating top-left card
    float posX = 0.022f;
    float posY = 0.042f;
    float width = 0.225f;      // Compact card width
    float wideWidth = 0.440f;  // Wide two-column floating dashboard width
    float scale = 1.0f;
    float glassOpacity = 0.80f;
    float cornerRadius = 14.0f; // px-scale corner rounding (0..22)
    int visibleRows = 10;
    int layoutMode = 0;        // 0 = Wide (two-column + embedded preview), 1 = Compact (single list + right preview)

    // Hotkey
    int openKey = 0x2D;        // VK_INSERT (ViceHook's reload key is moved to Pause automatically)

    // Navigation & input toggles (each independently switchable!)
    bool navArrows = true;
    bool navWasd = true;
    bool navNumpad = true;
    bool navQeSections = true;
    bool mouseEnabled = true;
    bool showCursor = true;       // Draws crisp custom arrow cursor on overlay while menu is open
    bool blockMouseCamera = true; // Keeps camera from spinning while moving mouse inside menu (VH_BLOCK_MOUSE_POINTER)
    bool useGamepad = true;

    // Visual & HUD watermark toggles
    bool welcomeDone = false;
    bool showPreviews = true;
    bool animations = true;
    bool showDescription = true;
    bool showFooter = true;
    bool showBreadcrumb = true;
    bool showStripes = false;
    bool showBorder = true;
    bool showHudPill = true;      // Top-right FPS watermark pill
    bool showHudFps = true;
    bool showHudLatency = true;   // "• 16.6ms" inside FPS watermark
    bool showHudCoords = false;   // Bottom-right coordinates pill
    bool showHudCash = true;      // Cash chip inside top-right pill
    bool accentSunGraphic = true;
    bool hideFromCapture = false;

    // Theme
    std::string themeName = "Electric Blue";
};

class ConfigManager {
public:
    void init(const std::string& baseDir);
    void load();
    void save() const;
    void resetDefaults();

    void loadThemes();
    bool selectTheme(const std::string& name);
    bool selectThemeIndex(int idx);
    int currentThemeIndex() const;

    const std::string& baseDir() const { return baseDir_; }
    std::string themesDir() const { return baseDir_ + "\\themes"; }
    std::string dataDir() const { return baseDir_ + "\\data"; }
    std::string configPath() const { return baseDir_ + "\\Vicefart.ini"; }
    std::string savedPlacesPath() const { return baseDir_ + "\\saved_places.ini"; }
    std::string favoritesPath() const { return baseDir_ + "\\favorites.ini"; }
    std::string savedVehiclesPath() const { return baseDir_ + "\\saved_vehicles.ini"; }
    std::string recentHashPath() const { return baseDir_ + "\\spawn_by_hash.ini"; }
    std::string loadoutsPath() const { return baseDir_ + "\\loadouts.txt"; }

    MenuConfig& cfg() { return cfg_; }
    const MenuConfig& cfg() const { return cfg_; }

    const Theme& theme() const { return themes_[activeTheme_]; }
    const std::vector<Theme>& themes() const { return themes_; }

    static bool parseColor(const std::string& val, uint32_t& out);
    static std::string keyName(int vk);
    static int parseKeyName(const std::string& raw, int fallbackVk);

private:
    void registerBuiltinThemes();
    void loadCustomThemeFile(const std::string& path);

    std::string baseDir_;
    MenuConfig cfg_;
    std::vector<Theme> themes_;
    int activeTheme_ = 0;
};

}  // namespace vf
