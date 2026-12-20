#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include "ui_types.h"

namespace vf {

// Manages live ViceHook 0.20.0 game preview textures (vehicles + weapons)
// and draws crisp vector silhouettes + spec cards when a texture is absent (e.g., shotguns/launchers/gadgets).
class PreviewCache {
public:
    void clear();

    // Returns texture id >= 0 if ready, -2 if store is opening/loading, -1 if unavailable.
    int queryTexture(const PreviewInfo& info, double now);

    // Draws a complete modern glass Preview Card into (x, y, w, h) (normalized 0..1 screen coords).
    void drawCard(const PreviewInfo& info, float x, float y, float w, float h,
                  float alpha, float scale, double now, const Theme& t);

    // Exact GTA VI UI texture name for vehicles (matches Kerosene vpreview.cpp / ttdb_ui.ttpf).
    static std::string vehicleTextureName(const std::string& modelName);

    // Exact verified GRID_SML_L_WPN_* archetype texture name from ttdb_ui.ttpf ("" if no match).
    static std::string weaponTextureName(const PreviewInfo& info);

private:
    struct Entry {
        int tex = -1;       // >= 0 ready, -1 none, -2 retrying
        bool triedRaw = false;
        double nextRetry = 0.0;
        uint64_t lastUsed = 0;
    };

    void evictIfNeeded();
    void drawSilhouette(const PreviewInfo& info, float cx, float cy, float w, float h,
                        float alpha, const Theme& t);

    std::unordered_map<std::string, Entry> entries_;
    std::unordered_map<std::string, int> weaponTex_;  // createTextureFromPixels ids (max 22, never recreated)
    bool ttpfTried_ = false;
    uint64_t useClock_ = 1;
    static constexpr size_t kMaxCached = 24;
};

}  // namespace vf
