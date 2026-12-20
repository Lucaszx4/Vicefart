#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "config.h"
#include "types.h"
#include "ui_renderer.h"

namespace vf {

struct WardrobeCatInfo { int idx; const char* name; int group; int count; };
struct WardrobeItemInfo { uint32_t id; std::string label; int cat; uint8_t gender; };
struct WornPieceInfo {
    uint32_t item = 0;
    uint32_t category = 0;
    std::string catName;
    uint64_t keyLo = 0;
    uint32_t keyHi = 0;
    bool hasKey = false;
};
struct SavedOutfit { std::string name; std::vector<WornPieceInfo> pieces; };

struct BodySliderInfo {
    const char* key;
    const char* label;
    int group;  // 0 Chest, 1 Belly, 2 Hips, 3 Legs, 4 Arms, 5 Back
    uint32_t more;
    uint32_t less;
};

struct BodyShapeState {
    float values[36] = {};
    float sizePct = 100.0f;  // 100 .. 125
    bool keepApplied = false;
};

class WardrobeAndBody {
public:
    WardrobeAndBody(ConfigManager& cfg, UiRenderer& ui);

    void init();
    void tick(double now);
    void turnOffAll();

    // Wardrobe catalog (6,311 items across 43 categories)
    static std::vector<WardrobeCatInfo> categories(int group);
    static std::vector<WardrobeItemInfo> itemsInCategory(int cat, int maxOut = 300);
    static std::vector<WardrobeItemInfo> searchItems(const std::string& q, int maxOut = 100);

    // Live MetaPed actions
    void takeOffEverything();
    void putClothesBack();
    void rebuildWardrobeLook();
    int savedBeforeStripCount() const { return int(lastStripped_.size()); }
    void wearItemHash(uint32_t item, const std::string& label, uint32_t pack = 0);
    void takeOffItemHash(uint32_t item, const std::string& label);
    void promptWearByHash();
    std::vector<WornPieceInfo> readWornPieces();
    std::string statusText() const;

    // Saved Outfits
    void saveCurrentOutfit(const std::string& name);
    void applySavedOutfit(size_t idx);
    void deleteSavedOutfit(size_t idx);
    const std::vector<SavedOutfit>& savedOutfits() const { return outfits_; }

    // Body Shape (36 sliders + Size 100..125%)
    BodyShapeState& bodyState() { return bs_; }
    static const std::vector<BodySliderInfo>& bodySliders();
    static const std::vector<std::string>& bodyGroupNames();
    void applyBodyShapeNow();
    void resetBodyShape();
    std::string bodyShapeStatus() const;

private:
    bool metapedCheck();
    bool bodyCheck();
    void loadOutfits();
    void saveOutfits() const;
    void saveStripSnapshot() const;
    void loadStripSnapshot();
    std::string outfitsPath() const { return cfg_.baseDir() + "\\outfits.ini"; }
    std::string stripSnapPath() const { return cfg_.baseDir() + "\\before_strip.ini"; }

    ConfigManager& cfg_;
    UiRenderer& ui_;
    BodyShapeState bs_;

    int metaState_ = 0;  // 0 unchecked, 1 ok, -1 bad
    bool metaFaulted_ = false;
    int bodyState_ = 0;
    float ownSize_ = 1.0f;
    double nextBodyTick_ = 0.0;
    std::vector<WornPieceInfo> lastStripped_;
    uint64_t lastStrippedModel_ = 0;
    std::vector<SavedOutfit> outfits_;
};

}  // namespace vf
