#include "config.h"
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace vf {

namespace {

std::string trim(std::string s) {
    auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

std::string lowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool parseBool(const std::string& v, bool def) {
    std::string l = lowerStr(trim(v));
    if (l == "1" || l == "true" || l == "yes" || l == "on") return true;
    if (l == "0" || l == "false" || l == "no" || l == "off") return false;
    return def;
}

float parseFloat(const std::string& v, float def) {
    try { return std::stof(trim(v)); } catch (...) { return def; }
}

int parseInt(const std::string& v, int def) {
    try { return std::stoi(trim(v), nullptr, 0); } catch (...) { return def; }
}

void ensureDir(const std::string& path) {
    CreateDirectoryA(path.c_str(), nullptr);
}

}  // namespace

bool ConfigManager::parseColor(const std::string& raw, uint32_t& out) {
    std::string s = trim(raw);
    if (s.empty()) return false;
    if (s[0] == '#') {
        std::string hex = s.substr(1);
        if (hex.size() == 6) {
            uint32_t rgb = static_cast<uint32_t>(std::stoul(hex, nullptr, 16));
            out = (rgb << 8) | 0xFFu;
            return true;
        }
        if (hex.size() == 8) {
            out = static_cast<uint32_t>(std::stoul(hex, nullptr, 16));
            return true;
        }
        return false;
    }
    if (s.find(',') != std::string::npos) {
        int r = 0, g = 0, b = 0, a = 255;
        char c1 = 0, c2 = 0, c3 = 0;
        std::istringstream iss(s);
        if ((iss >> r >> c1 >> g >> c2 >> b) && c1 == ',' && c2 == ',') {
            if ((iss >> c3 >> a) && c3 != ',') a = 255;
            r = std::clamp(r, 0, 255);
            g = std::clamp(g, 0, 255);
            b = std::clamp(b, 0, 255);
            a = std::clamp(a, 0, 255);
            out = (uint32_t(r) << 24) | (uint32_t(g) << 16) | (uint32_t(b) << 8) | uint32_t(a);
            return true;
        }
    }
    return false;
}

std::string ConfigManager::keyName(int vk) {
    if (vk >= 'A' && vk <= 'Z') return std::string(1, char(vk));
    if (vk >= '0' && vk <= '9') return std::string(1, char(vk));
    switch (vk) {
        case VK_F1: return "F1";
        case VK_F2: return "F2";
        case VK_F3: return "F3";
        case VK_F4: return "F4";
        case VK_F5: return "F5";
        case VK_F6: return "F6";
        case VK_F7: return "F7";
        case VK_F8: return "F8";
        case VK_F9: return "F9";
        case VK_F10: return "F10";
        case VK_F11: return "F11";
        case VK_F12: return "F12";
        case VK_INSERT: return "Insert";
        case VK_DELETE: return "Delete";
        case VK_HOME: return "Home";
        case VK_END: return "End";
        case VK_PRIOR: return "PgUp";
        case VK_NEXT: return "PgDn";
        case VK_PAUSE: return "Pause";
        case VK_MULTIPLY: return "Num *";
        case VK_ADD: return "Num +";
        case VK_SUBTRACT: return "Num -";
        case VK_DIVIDE: return "Num /";
        case VK_OEM_3: return "~";
        case VK_BACK: return "Backspace";
        default: {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "0x%X", vk);
            return buf;
        }
    }
}

int ConfigManager::parseKeyName(const std::string& raw, int fallbackVk) {
    std::string s = lowerStr(trim(raw));
    if (s.empty()) return fallbackVk;
    if (s == "ins" || s == "insert") return VK_INSERT;
    if (s == "del" || s == "delete") return VK_DELETE;
    if (s == "home") return VK_HOME;
    if (s == "end") return VK_END;
    if (s == "pgup" || s == "pageup" || s == "page up") return VK_PRIOR;
    if (s == "pgdn" || s == "pagedown" || s == "page down") return VK_NEXT;
    if (s == "pause" || s == "break") return VK_PAUSE;
    if (s == "num *" || s == "num*" || s == "multiply") return VK_MULTIPLY;
    if (s == "num +" || s == "num+" || s == "add") return VK_ADD;
    if (s == "num -" || s == "num-" || s == "subtract") return VK_SUBTRACT;
    if (s == "num /" || s == "num/" || s == "divide") return VK_DIVIDE;
    if (s == "~" || s == "`" || s == "tilde" || s == "grave") return VK_OEM_3;
    if (s.size() >= 2 && s[0] == 'f') {
        int n = parseInt(s.substr(1), 0);
        if (n >= 1 && n <= 12) return VK_F1 + (n - 1);
    }
    if (s.size() == 1 && s[0] >= 'a' && s[0] <= 'z') return std::toupper(static_cast<unsigned char>(s[0]));
    if (s.size() == 1 && s[0] >= '0' && s[0] <= '9') return int(s[0]);
    int v = parseInt(s, fallbackVk);
    return (v >= 0x08 && v <= 0xFE) ? v : fallbackVk;
}

void ConfigManager::init(const std::string& baseDir) {
    baseDir_ = baseDir;
    ensureDir(baseDir_);
    ensureDir(themesDir());
    ensureDir(dataDir());
    loadThemes();
    load();
    selectTheme(cfg_.themeName);
}

void ConfigManager::registerBuiltinThemes() {
    themes_.clear();

    auto makeModernBlue = [](const char* name, uint32_t acc, uint32_t acc2, uint32_t panel, uint32_t bar) {
        Theme t;
        t.name = name;
        t.bannerTop = bar;
        t.bannerMid = 0x0A1224FF;
        t.bannerBottom = 0x060B16FF;
        t.sunTop = acc2;
        t.sunBottom = acc;
        t.accent = acc;
        t.accent2 = acc2;
        t.panelBg = panel;
        t.rowAlt = 0xFFFFFF08;
        t.titleBar = 0x0B1326F5;
        t.breadcrumbBg = 0x080E1CEB;
        t.descBg = 0x070C18F2;
        t.footerBg = 0x050914F5;
        t.border = (acc & 0xFFFFFF00u) | 0x55u;
        t.glow = (acc & 0xFFFFFF00u) | 0x26u;
        t.selBg = (acc & 0xFFFFFF00u) | 0x36u;
        t.selBgRight = (acc2 & 0xFFFFFF00u) | 0x16u;
        t.selBar = acc2;
        t.toggleOn = acc;
        t.toggleOff = 0xFFFFFF22;
        t.toggleKnob = 0xFFFFFFFF;
        t.sliderTrack = 0xFFFFFF24;
        t.scrollTrack = 0xFFFFFF0D;
        t.scrollThumb = (acc & 0xFFFFFF00u) | 0xB8u;
        t.text = 0xF1F5F9FF;
        t.textSelected = 0xFFFFFFFF;
        t.textDim = 0x94A3B8FF;
        t.textMuted = 0x64748BFF;
        t.ok = 0x34D399FF;
        t.warn = 0xFBBF24FF;
        t.danger = 0xFB7185FF;
        return t;
    };

    // 1-4. Modern Structured Glassmorphic Blue Presets (default: Electric Blue)
    themes_.push_back(makeModernBlue("Electric Blue", 0x3B82F6FF, 0x60A5FAFF, 0x090F1DE8, 0x122244FF));
    themes_.push_back(makeModernBlue("Ice Blue",      0x60A5FAFF, 0x93C5FDFF, 0x08111EE8, 0x132642FF));
    themes_.push_back(makeModernBlue("Cobalt",        0x2563EBFF, 0x60A5FAFF, 0x070D1CE8, 0x101E44FF));
    themes_.push_back(makeModernBlue("Leonida Cyan",  0x06B6D4FF, 0x22D3EEFF, 0x07131BE8, 0x0C2836FF));

    // 5. Sunset Vapor
    {
        Theme t;
        t.name = "Sunset Vapor";
        t.bannerTop = 0xE83282FF;
        t.bannerMid = 0x6A249EFF;
        t.bannerBottom = 0x130F28FF;
        t.sunTop = 0xFFE36EFF;
        t.sunBottom = 0xFF3E8AFF;
        t.accent = 0xFF3E9EFF;
        t.accent2 = 0x2CE6FFFF;
        t.panelBg = 0x0C0D18E6;
        t.rowAlt = 0x15172C7A;
        t.titleBar = 0x13152AF2;
        t.breadcrumbBg = 0x0E1020E8;
        t.descBg = 0x0A0B14F0;
        t.footerBg = 0x070810F5;
        t.border = 0xFF3E9E60;
        t.glow = 0x2CE6FF22;
        t.selBg = 0xFF3E9E44;
        t.selBgRight = 0x2CE6FF20;
        t.selBar = 0x2CE6FFFF;
        t.toggleOn = 0x2CE6FFFF;
        t.toggleOff = 0x353A55FF;
        t.scrollThumb = 0xFF3E9ED0;
        themes_.push_back(t);
    }

    // 2. Ocean Drive
    {
        Theme t;
        t.name = "Ocean Drive";
        t.bannerTop = 0x0EA5C6FF;
        t.bannerMid = 0x0B5480FF;
        t.bannerBottom = 0x081726FF;
        t.sunTop = 0x8EF9F3FF;
        t.sunBottom = 0x0EA5C6FF;
        t.accent = 0x2AE8D7FF;
        t.accent2 = 0x4EA8FFFF;
        t.panelBg = 0x07121CE8;
        t.rowAlt = 0x0D1F307A;
        t.titleBar = 0x0A1C2BF2;
        t.breadcrumbBg = 0x081622E8;
        t.descBg = 0x061018F0;
        t.footerBg = 0x050C14F5;
        t.border = 0x2AE8D758;
        t.glow = 0x4EA8FF22;
        t.selBg = 0x2AE8D738;
        t.selBgRight = 0x4EA8FF1E;
        t.selBar = 0x2AE8D7FF;
        t.toggleOn = 0x2AE8D7FF;
        t.toggleOff = 0x284052FF;
        t.scrollThumb = 0x2AE8D7CC;
        themes_.push_back(t);
    }

    // 3. Acid Lime
    {
        Theme t;
        t.name = "Acid Lime";
        t.bannerTop = 0x7AE832FF;
        t.bannerMid = 0x1E6B38FF;
        t.bannerBottom = 0x0D1712FF;
        t.sunTop = 0xE6FF6BFF;
        t.sunBottom = 0x38D96AFF;
        t.accent = 0xA8FF3EFF;
        t.accent2 = 0x2EFFB4FF;
        t.panelBg = 0x0B100EE8;
        t.rowAlt = 0x141F197A;
        t.titleBar = 0x111A14F2;
        t.breadcrumbBg = 0x0D1510E8;
        t.descBg = 0x090E0BF0;
        t.footerBg = 0x070B09F5;
        t.border = 0xA8FF3E58;
        t.glow = 0x2EFFB420;
        t.selBg = 0xA8FF3E36;
        t.selBgRight = 0x2EFFB41C;
        t.selBar = 0xA8FF3EFF;
        t.toggleOn = 0xA8FF3EFF;
        t.toggleOff = 0x2E3D33FF;
        t.scrollThumb = 0xA8FF3ECC;
        themes_.push_back(t);
    }

    // 4. Blood Orange
    {
        Theme t;
        t.name = "Blood Orange";
        t.bannerTop = 0xFF6B2BFF;
        t.bannerMid = 0xA82038FF;
        t.bannerBottom = 0x1A0B0EFF;
        t.sunTop = 0xFFD966FF;
        t.sunBottom = 0xFF4726FF;
        t.accent = 0xFF7A2EFF;
        t.accent2 = 0xFF3E64FF;
        t.panelBg = 0x140B0DE8;
        t.rowAlt = 0x2413177A;
        t.titleBar = 0x1F1014F2;
        t.breadcrumbBg = 0x180C0FE8;
        t.descBg = 0x12090BF0;
        t.footerBg = 0x0E0708F5;
        t.border = 0xFF7A2E60;
        t.glow = 0xFF3E6424;
        t.selBg = 0xFF7A2E42;
        t.selBgRight = 0xFF3E641E;
        t.selBar = 0xFFD166FF;
        t.toggleOn = 0xFF7A2EFF;
        t.toggleOff = 0x4A2B30FF;
        t.scrollThumb = 0xFF7A2ECC;
        themes_.push_back(t);
    }

    // 5. Ghost Glass
    {
        Theme t;
        t.name = "Ghost Glass";
        t.bannerTop = 0x2A2F3DFF;
        t.bannerMid = 0x181B24FF;
        t.bannerBottom = 0x0E1016FF;
        t.sunTop = 0xFFFFFFCC;
        t.sunBottom = 0x9AA5C288;
        t.accent = 0xE6ECFFFF;
        t.accent2 = 0x8BA4D6FF;
        t.panelBg = 0x0D0F14E2;
        t.rowAlt = 0x191D2670;
        t.titleBar = 0x151820EE;
        t.breadcrumbBg = 0x101319E4;
        t.descBg = 0x0C0E12EC;
        t.footerBg = 0x090A0EF2;
        t.border = 0xFFFFFF35;
        t.glow = 0xFFFFFF14;
        t.selBg = 0xFFFFFF2A;
        t.selBgRight = 0x8BA4D618;
        t.selBar = 0xFFFFFFFF;
        t.toggleOn = 0xE6ECFFFF;
        t.toggleOff = 0x353A4AFF;
        t.scrollThumb = 0xFFFFFFB0;
        themes_.push_back(t);
    }

    // 6. Retro Gold
    {
        Theme t;
        t.name = "Retro Gold";
        t.bannerTop = 0xD4A237FF;
        t.bannerMid = 0x6E4917FF;
        t.bannerBottom = 0x171109FF;
        t.sunTop = 0xFFF0A6FF;
        t.sunBottom = 0xD48A24FF;
        t.accent = 0xF5C75CFF;
        t.accent2 = 0xFF9F45FF;
        t.panelBg = 0x110E09EA;
        t.rowAlt = 0x1E180F78;
        t.titleBar = 0x1A140DF2;
        t.breadcrumbBg = 0x14100AE8;
        t.descBg = 0x0F0C08F0;
        t.footerBg = 0x0B0906F5;
        t.border = 0xF5C75C5C;
        t.glow = 0xFF9F451E;
        t.selBg = 0xF5C75C38;
        t.selBgRight = 0xFF9F451C;
        t.selBar = 0xF5C75CFF;
        t.toggleOn = 0xF5C75CFF;
        t.toggleOff = 0x423828FF;
        t.scrollThumb = 0xF5C75CCC;
        themes_.push_back(t);
    }
}

void ConfigManager::loadCustomThemeFile(const std::string& path) {
    std::ifstream in(path);
    if (!in) return;

    Theme t = themes_.front();
    t.isCustom = true;
    auto slash = path.find_last_of("\\/");
    std::string fname = (slash == std::string::npos) ? path : path.substr(slash + 1);
    auto dot = fname.find_last_of('.');
    t.name = (dot == std::string::npos) ? fname : fname.substr(0, dot);

    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = lowerStr(trim(line.substr(0, eq)));
        std::string val = trim(line.substr(eq + 1));

        if (key == "name" && !val.empty()) { t.name = val; continue; }
        if (key == "base") {
            for (const auto& b : themes_) {
                if (!b.isCustom && lowerStr(b.name) == lowerStr(val)) {
                    std::string keepName = t.name;
                    t = b;
                    t.name = keepName;
                    t.isCustom = true;
                    break;
                }
            }
            continue;
        }

        uint32_t c = 0;
        if (!parseColor(val, c)) continue;
        if (key == "banner_top") t.bannerTop = c;
        else if (key == "banner_mid") t.bannerMid = c;
        else if (key == "banner_bottom") t.bannerBottom = c;
        else if (key == "sun_top") t.sunTop = c;
        else if (key == "sun_bottom") t.sunBottom = c;
        else if (key == "accent") t.accent = c;
        else if (key == "accent2") t.accent2 = c;
        else if (key == "panel" || key == "panel_bg") t.panelBg = c;
        else if (key == "row_alt" || key == "row_stripe") t.rowAlt = c;
        else if (key == "title_bar") t.titleBar = c;
        else if (key == "breadcrumb") t.breadcrumbBg = c;
        else if (key == "description" || key == "desc_bg") t.descBg = c;
        else if (key == "footer") t.footerBg = c;
        else if (key == "border") t.border = c;
        else if (key == "glow") t.glow = c;
        else if (key == "selection" || key == "sel_bg") t.selBg = c;
        else if (key == "selection_right" || key == "sel_bg_right") t.selBgRight = c;
        else if (key == "selection_bar" || key == "sel_bar") t.selBar = c;
        else if (key == "toggle_on") t.toggleOn = c;
        else if (key == "toggle_off") t.toggleOff = c;
        else if (key == "slider_track") t.sliderTrack = c;
        else if (key == "scroll_thumb") t.scrollThumb = c;
        else if (key == "text") t.text = c;
        else if (key == "text_selected") t.textSelected = c;
        else if (key == "text_dim") t.textDim = c;
        else if (key == "text_muted") t.textMuted = c;
    }

    themes_.push_back(t);
}

void ConfigManager::loadThemes() {
    std::string keep = themes_.empty() ? cfg_.themeName : themes_[activeTheme_].name;
    registerBuiltinThemes();

    std::string pattern = themesDir() + "\\*.ini";
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                loadCustomThemeFile(themesDir() + "\\" + fd.cFileName);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }

    selectTheme(keep);
}

bool ConfigManager::selectTheme(const std::string& name) {
    std::string want = lowerStr(name);
    for (size_t i = 0; i < themes_.size(); ++i) {
        if (lowerStr(themes_[i].name) == want) {
            activeTheme_ = static_cast<int>(i);
            cfg_.themeName = themes_[i].name;
            return true;
        }
    }
    activeTheme_ = 0;
    cfg_.themeName = themes_[0].name;
    return false;
}

bool ConfigManager::selectThemeIndex(int idx) {
    if (themes_.empty()) return false;
    int n = static_cast<int>(themes_.size());
    idx = ((idx % n) + n) % n;
    activeTheme_ = idx;
    cfg_.themeName = themes_[activeTheme_].name;
    return true;
}

int ConfigManager::currentThemeIndex() const {
    return activeTheme_;
}

void ConfigManager::resetDefaults() {
    cfg_ = MenuConfig{};
    selectTheme(cfg_.themeName);
}

void ConfigManager::load() {
    std::ifstream in(configPath());
    if (!in) return;

    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = lowerStr(trim(line.substr(0, eq)));
        std::string val = trim(line.substr(eq + 1));

        if (key == "pos_x") cfg_.posX = std::clamp(parseFloat(val, cfg_.posX), 0.0f, 0.88f);
        else if (key == "pos_y") cfg_.posY = std::clamp(parseFloat(val, cfg_.posY), 0.0f, 0.85f);
        else if (key == "width") cfg_.width = std::clamp(parseFloat(val, cfg_.width), 0.17f, 0.36f);
        else if (key == "wide_width") cfg_.wideWidth = std::clamp(parseFloat(val, cfg_.wideWidth), 0.36f, 0.72f);
        else if (key == "scale") cfg_.scale = std::clamp(parseFloat(val, cfg_.scale), 0.75f, 1.35f);
        else if (key == "glass_opacity") cfg_.glassOpacity = std::clamp(parseFloat(val, cfg_.glassOpacity), 0.45f, 1.0f);
        else if (key == "corner_radius") cfg_.cornerRadius = std::clamp(parseFloat(val, cfg_.cornerRadius), 0.0f, 22.0f);
        else if (key == "visible_rows") cfg_.visibleRows = std::clamp(parseInt(val, cfg_.visibleRows), 6, 16);
        else if (key == "layout_mode") {
            std::string lv = lowerStr(val);
            if (lv == "compact" || lv == "small" || lv == "1") cfg_.layoutMode = 1;
            else cfg_.layoutMode = 0;
        }
        else if (key == "open_key") cfg_.openKey = parseKeyName(val, cfg_.openKey);
        else if (key == "welcome_done") cfg_.welcomeDone = parseBool(val, cfg_.welcomeDone);
        else if (key == "show_previews") cfg_.showPreviews = parseBool(val, cfg_.showPreviews);
        else if (key == "nav_arrows") cfg_.navArrows = parseBool(val, cfg_.navArrows);
        else if (key == "nav_wasd") cfg_.navWasd = parseBool(val, cfg_.navWasd);
        else if (key == "nav_numpad") cfg_.navNumpad = parseBool(val, cfg_.navNumpad);
        else if (key == "nav_qe_sections") cfg_.navQeSections = parseBool(val, cfg_.navQeSections);
        else if (key == "show_cursor") cfg_.showCursor = parseBool(val, cfg_.showCursor);
        else if (key == "block_mouse_camera") cfg_.blockMouseCamera = parseBool(val, cfg_.blockMouseCamera);
        else if (key == "animations") cfg_.animations = parseBool(val, cfg_.animations);
        else if (key == "show_description") cfg_.showDescription = parseBool(val, cfg_.showDescription);
        else if (key == "show_footer") cfg_.showFooter = parseBool(val, cfg_.showFooter);
        else if (key == "show_breadcrumb") cfg_.showBreadcrumb = parseBool(val, cfg_.showBreadcrumb);
        else if (key == "show_stripes") cfg_.showStripes = parseBool(val, cfg_.showStripes);
        else if (key == "show_border") cfg_.showBorder = parseBool(val, cfg_.showBorder);
        else if (key == "show_hud_pill") cfg_.showHudPill = parseBool(val, cfg_.showHudPill);
        else if (key == "show_hud_fps") cfg_.showHudFps = parseBool(val, cfg_.showHudFps);
        else if (key == "show_hud_latency") cfg_.showHudLatency = parseBool(val, cfg_.showHudLatency);
        else if (key == "show_hud_coords") cfg_.showHudCoords = parseBool(val, cfg_.showHudCoords);
        else if (key == "show_hud_cash") cfg_.showHudCash = parseBool(val, cfg_.showHudCash);
        else if (key == "mouse_enabled") cfg_.mouseEnabled = parseBool(val, cfg_.mouseEnabled);
        else if (key == "accent_sun") cfg_.accentSunGraphic = parseBool(val, cfg_.accentSunGraphic);
        else if (key == "use_gamepad") cfg_.useGamepad = parseBool(val, cfg_.useGamepad);
        else if (key == "hide_from_capture") cfg_.hideFromCapture = parseBool(val, cfg_.hideFromCapture);
        else if (key == "theme" && !val.empty()) cfg_.themeName = val;
    }
}

void ConfigManager::save() const {
    std::ofstream out(configPath(), std::ios::trunc);
    if (!out) return;
    out << "# Vicefart Story-Mode Menu Configuration\n"
        << "# Tip: open_key accepts Insert, F1..F12, Home, End, PgUp, PgDn, Pause, Num *, A..Z, or 0xVK\n"
        << "# Tip: layout_mode accepts wide or compact\n"
        << "[ui]\n"
        << "theme = " << cfg_.themeName << "\n"
        << "layout_mode = " << (cfg_.layoutMode == 1 ? "compact" : "wide") << "\n"
        << "welcome_done = " << (cfg_.welcomeDone ? 1 : 0) << "\n"
        << "show_previews = " << (cfg_.showPreviews ? 1 : 0) << "\n"
        << "pos_x = " << cfg_.posX << "\n"
        << "pos_y = " << cfg_.posY << "\n"
        << "width = " << cfg_.width << "\n"
        << "wide_width = " << cfg_.wideWidth << "\n"
        << "scale = " << cfg_.scale << "\n"
        << "glass_opacity = " << cfg_.glassOpacity << "\n"
        << "corner_radius = " << cfg_.cornerRadius << "\n"
        << "visible_rows = " << cfg_.visibleRows << "\n"
        << "open_key = " << keyName(cfg_.openKey) << "\n"
        << "nav_arrows = " << (cfg_.navArrows ? 1 : 0) << "\n"
        << "nav_wasd = " << (cfg_.navWasd ? 1 : 0) << "\n"
        << "nav_numpad = " << (cfg_.navNumpad ? 1 : 0) << "\n"
        << "nav_qe_sections = " << (cfg_.navQeSections ? 1 : 0) << "\n"
        << "show_cursor = " << (cfg_.showCursor ? 1 : 0) << "\n"
        << "block_mouse_camera = " << (cfg_.blockMouseCamera ? 1 : 0) << "\n"
        << "animations = " << (cfg_.animations ? 1 : 0) << "\n"
        << "show_description = " << (cfg_.showDescription ? 1 : 0) << "\n"
        << "show_footer = " << (cfg_.showFooter ? 1 : 0) << "\n"
        << "show_breadcrumb = " << (cfg_.showBreadcrumb ? 1 : 0) << "\n"
        << "show_stripes = " << (cfg_.showStripes ? 1 : 0) << "\n"
        << "show_border = " << (cfg_.showBorder ? 1 : 0) << "\n"
        << "show_hud_pill = " << (cfg_.showHudPill ? 1 : 0) << "\n"
        << "show_hud_fps = " << (cfg_.showHudFps ? 1 : 0) << "\n"
        << "show_hud_latency = " << (cfg_.showHudLatency ? 1 : 0) << "\n"
        << "show_hud_coords = " << (cfg_.showHudCoords ? 1 : 0) << "\n"
        << "show_hud_cash = " << (cfg_.showHudCash ? 1 : 0) << "\n"
        << "mouse_enabled = " << (cfg_.mouseEnabled ? 1 : 0) << "\n"
        << "accent_sun = " << (cfg_.accentSunGraphic ? 1 : 0) << "\n"
        << "use_gamepad = " << (cfg_.useGamepad ? 1 : 0) << "\n"
        << "hide_from_capture = " << (cfg_.hideFromCapture ? 1 : 0) << "\n";
}

}  // namespace vf
