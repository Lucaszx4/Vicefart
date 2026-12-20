#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace vf {

enum class ItemKind {
    Action,
    Toggle,
    IntSlider,
    FloatSlider,
    Choice,
    Submenu,
    Search,
    Info,
    Divider,
};

struct Badge {
    std::string text;
    uint32_t color = 0;  // 0 uses theme accent
};

enum class PreviewKind {
    None,
    Vehicle,
    Weapon,
    Ped,
    Object,
    Item,
    Wardrobe,
};

struct PreviewInfo {
    PreviewKind kind = PreviewKind::None;
    std::string modelName;   // Spawn code / texture base (e.g. "banshee", "polmav")
    std::string title;       // Display title
    std::string category;    // e.g. "Sports", "Helicopters", "Pistols"
    std::string meta;        // e.g. "9mm  Semi-Auto  Klose"
    std::string desc;        // Optional short blurb
    uint64_t hash = 0;       // 64-bit model key or 32-bit item/weapon hash
};

struct MenuItem {
    ItemKind kind = ItemKind::Action;
    std::string label;
    std::string description;
    std::string rightText;    // Optional value readout for Info/Action rows
    Badge badge;
    PreviewInfo preview;

    // Bindings (optional — either pointer or callback)
    bool* boolVal = nullptr;
    int* intVal = nullptr;
    float* floatVal = nullptr;

    int intMin = 0, intMax = 100, intStep = 1;
    float floatMin = 0.0f, floatMax = 1.0f, floatStep = 0.1f;
    std::string floatFmt = "%.2f";
    std::vector<std::string> choices;
    std::string targetPageId;

    // Callbacks executed on script thread
    std::function<void()> onAction;
    std::function<void(bool)> onToggle;
    std::function<void(int)> onInt;
    std::function<void(float)> onFloat;
    std::function<std::string()> dynamicRight;  // Live value label
};

struct MenuPage {
    std::string id;
    std::string title;
    std::string subtitle;
    std::vector<MenuItem> items;
    std::function<void(MenuPage&)> onOpen;  // Lazy rebuild hook
    int selected = 0;
    float scrollPos = 0.0f;
    float targetScroll = 0.0f;
    bool searchable = true;
};

struct Theme {
    std::string name;
    bool isCustom = false;

    // Header / banner gradient (0xRRGGBBAA)
    uint32_t bannerTop     = 0xE62E88FF;
    uint32_t bannerMid     = 0x6E269BFF;
    uint32_t bannerBottom  = 0x16122CFF;
    uint32_t sunTop        = 0xFFE066FF;
    uint32_t sunBottom     = 0xFF3E8AFF;

    // Accents
    uint32_t accent        = 0xFF3E9EFF;
    uint32_t accent2       = 0x2CE6FFFF;

    // Surfaces
    uint32_t panelBg       = 0x0C0D18E6;
    uint32_t rowAlt        = 0x14162888;
    uint32_t titleBar      = 0x131528F2;
    uint32_t breadcrumbBg  = 0x0E1020E6;
    uint32_t descBg        = 0x0B0C16F0;
    uint32_t footerBg      = 0x080912F5;
    uint32_t border        = 0xFF3E9E55;
    uint32_t glow          = 0x2CE6FF28;

    // Selection & Controls
    uint32_t selBg         = 0xFF3E9E3C;
    uint32_t selBgRight    = 0x2CE6FF22;
    uint32_t selBar        = 0x2CE6FFFF;
    uint32_t toggleOn      = 0x2CE6FFFF;
    uint32_t toggleOff     = 0x393E5AFF;
    uint32_t toggleKnob    = 0xFFFFFFFF;
    uint32_t sliderTrack   = 0x252840EE;
    uint32_t scrollTrack   = 0x1E2136AA;
    uint32_t scrollThumb   = 0xFF3E9ECC;

    // Typography
    uint32_t text          = 0xF3F5FFFF;
    uint32_t textSelected  = 0xFFFFFFFF;
    uint32_t textDim       = 0x9FA6C4FF;
    uint32_t textMuted     = 0x676E8CFF;
    uint32_t textShadow    = 0x000000A0;

    // Semantic badges
    uint32_t ok            = 0x3DF5A8FF;
    uint32_t warn          = 0xFFD166FF;
    uint32_t danger        = 0xFF5C77FF;
};

enum class ToastKind { Info, Success, Warning, Error };

struct Toast {
    std::string title;
    std::string body;
    ToastKind kind = ToastKind::Info;
    float elapsed = 0.0f;
    float duration = 3.6f;
};

struct ColorUtil {
    static inline uint32_t withAlpha(uint32_t rgba, float alphaMul) {
        if (alphaMul <= 0.0f) return rgba & 0xFFFFFF00u;
        if (alphaMul >= 1.0f) return rgba;
        uint32_t a = uint32_t(float(rgba & 0xFFu) * alphaMul);
        if (a > 255u) a = 255u;
        return (rgba & 0xFFFFFF00u) | a;
    }

    static inline uint32_t lerp(uint32_t c1, uint32_t c2, float t) {
        if (t <= 0.0f) return c1;
        if (t >= 1.0f) return c2;
        auto ch = [&](int shift) -> uint32_t {
            float a = float((c1 >> shift) & 0xFFu);
            float b = float((c2 >> shift) & 0xFFu);
            return uint32_t(a + (b - a) * t + 0.5f) & 0xFFu;
        };
        return (ch(24) << 24) | (ch(16) << 16) | (ch(8) << 8) | ch(0);
    }
};

}  // namespace vf
