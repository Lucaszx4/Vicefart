#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "config.h"
#include "types.h"
#include "ui_renderer.h"

namespace vf {

struct VisualsState {
    // Ped ESP
    bool pedEsp = false;
    bool pedHostileOnly = false;
    bool pedShowDead = false;
    bool pedTracers = false;
    bool pedHealthBar = true;
    bool pedDistance = true;
    bool pedArrows = true;
    int pedBoxStyle = 2;  // 0 Off, 1 Full, 2 Corners
    int pedMaxDist = 100;
    int pedMaxCount = 16;

    // Vehicle ESP
    bool vehEsp = false;
    bool vehTracers = false;
    bool vehDistance = true;
    bool vehHealthBar = false;
    int vehBoxStyle = 2;
    int vehMaxDist = 150;
    int vehMaxCount = 12;

    // Waypoint Marker
    bool waypointMarker = false;
    bool waypointArrow = true;

    // Crosshair
    bool crosshair = false;
    bool crosshairOnlyAim = false;
    bool crosshairOutline = true;
    int crosshairStyle = 2;  // 0 Dot, 1 Cross, 2 Cross+Dot, 3 T-Shape, 4 Square
    int crosshairSize = 7;
    int crosshairGap = 3;
    int crosshairThick = 2;
    int crosshairColorIdx = 5;

    // Radar
    bool radar = false;
    bool radarRotate = true;
    bool radarPeds = true;
    bool radarVehicles = true;
    bool radarWaypoint = true;
    int radarCorner = 0;  // 0 TL, 1 TR, 2 BL, 3 BR
    int radarRange = 1;   // 50, 100, 200, 400
    int radarSize = 1;    // Small, Med, Large

    // Speedometer
    bool speedo = false;
    int speedoUnits = 0;   // 0 MPH, 1 KM/H, 2 M/S
    int speedoPlace = 0;   // 0 Bottom Right, 1 Bottom Centre, 2 Top Right

    // Capture / clean mode
    bool showInClean = false;
    int opacityPct = 100;

    // Aim Assist / Silent Bullet (Kerosene-proven design)
    bool aimAssist = false;
    int aimMode = 1;            // 0 Off, 1 Silent Aim (Bullet), 2 Silent Aim (Direct Hit)
    int aimPart = 0;            // 0 Head, 1 Chest
    int aimFilter = 2;          // 0 Hostile Only, 1 All Living (minus friendly), 2 All Living Peds
    bool aimLos = true;         // Line-of-sight probe (max 3 nearest)
    bool aimDrawFov = true;     // Smooth circle around crosshair while gun held
    bool aimOnlyWhileAiming = false;
    bool aimDrawLock = true;    // Crisp lock square + dotted lead line
    bool aimTargetChest = false; // Kept for compatibility
    int aimFovPct = 14;         // FOV circle radius as % of screen height (3..35)
    int aimFovPx = 140;         // Legacy alias kept for menu compatibility
    int aimMaxDist = 120;       // Max distance (m)
    int aimDamage = 100;        // Damage per shot (head deals 2x)
};

class Visuals {
public:
    Visuals(ConfigManager& cfg, UiRenderer& ui);

    void tick(float dt, double now);
    void render(bool menuOpen, bool cleanMode, const HudSnapshot& hud);
    void resetPeakSpeed() { speedoPeak_ = 0.0f; }
    void turnOffAll();

    VisualsState& state() { return st_; }
    const VisualsState& state() const { return st_; }

    static const std::vector<std::string>& boxNames();
    static const std::vector<std::string>& chStyleNames();
    static const std::vector<std::string>& colorNames();
    static const std::vector<std::string>& radarCornerNames();
    static const std::vector<std::string>& radarRangeNames();
    static const std::vector<std::string>& radarSizeNames();
    static const std::vector<std::string>& speedoUnitNames();
    static const std::vector<std::string>& speedoPlaceNames();
    static const std::vector<std::string>& aimModeNames();
    static const std::vector<std::string>& aimPartNames();
    static const std::vector<std::string>& aimFilterNames();
    std::string aimLockedSummary() const;

private:
    struct CachedPed {
        Ped ent;
        Vector3 pos;
        float dist;
        int hp, maxHp;
        bool dead;
        bool hostile;
    };
    struct CachedVeh {
        Vehicle ent;
        Vector3 pos;
        float dist;
        float engineHp;
    };

    void updateScan(double now);
    void refreshTrackedEntities();
    void updateSpeedo(float dt);
    void scanAimCandidates(double now);
    void selectAimLock();
    bool followAimLock();
    void settleAimShots(double now);
    void fireAimShot(double now);
    void updateAimAssist(double now);
    void drawAimOverlay(const Theme& t, float op);
    void drawBox(float x, float y, float w, float h, int style, float thick, uint32_t col);
    void drawArrow(float sx, float sy, uint32_t col, float size);
    void drawPedEsp(const Theme& t, float op);
    void drawVehEsp(const Theme& t, float op);
    void drawWaypoint(const Theme& t, float op);
    void drawCrosshair(const Theme& t, float op);
    void drawRadar(const Theme& t, float op);
    void drawSpeedo(const Theme& t, float op);

    ConfigManager& cfg_;
    UiRenderer& ui_;
    VisualsState st_;

    std::vector<CachedPed> peds_;
    std::vector<CachedVeh> vehs_;
    double nextScan_ = 0.0;
    double readyAt_ = -1.0;

    // Speedometer
    Vehicle speedoVeh_{};
    float speedoShown_ = 0.0f;
    float speedoPeak_ = 0.0f;
    bool speedoInVeh_ = false;

    // Aim assist (no flicker: 4 Hz scan, 15 Hz select, every-frame follow)
    struct AimCandidate { Ped ped; uint64_t model = 0; };
    struct AimLock {
        Ped ped;
        uint64_t model = 0;
        Vector3 aim{};
        float sx = 0.0f, sy = 0.0f, distance = 0.0f, radius = 0.0f;
    };
    struct AimShot {
        Ped target;
        uint32_t weapon = 0;
        int hpBefore = 0, damage = 0;
        Vector3 dir{};
        double due = 0.0;
    };
    std::vector<AimCandidate> aimCands_;
    std::vector<AimShot> aimInFlight_;
    AimLock aimLock_{};
    uint32_t aimWeapon_ = 0;
    bool aimArmed_ = false;
    bool aimProbeWarned_ = false;
    double nextAimScan_ = 0.0;
    double nextAimSelect_ = 0.0;
    double nextAimShot_ = 0.0;
    Ped lockedPed_{};
};

}  // namespace vf
