#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "config.h"
#include "data_catalog.h"
#include "types.h"
#include "ui_renderer.h"

namespace vf {

struct SandboxBuildState {
    // Extra Sandbox Toys (bringing total to 20+)
    bool tornado = false;
    bool blackHole = false;
    bool vehicleGun = false;
    bool telekinesis = false;
    bool superPunch = false;
    bool ignitionTouch = false;
    bool chainExplosions = false;
    bool freezeGun = false;
    bool gravityGun = false;
    bool ragdollGun = false;
    bool groundSlam = false;
    bool zombieMode = false;

    // First person & Ghost Observer
    bool firstPerson = false;
    float firstPersonFov = 78.0f;
    bool ghostObserver = false;

    // Build 1.0.2.1 memory helpers (strictly timestamp + byte-verified + SEH)
    bool fixGameWeather = false;
    bool fixWeatherLetGo = true;
    int fixWeatherSeason = 0;  // 0 Follow Story, 1..8 seasons

    // Clock Date
    int clockYear = 2026;
    int clockMonth = 7;
    int clockDay = 15;
};

class SandboxAndBuilds {
public:
    SandboxAndBuilds(ConfigManager& cfg, DataCatalog& cat, UiRenderer& ui);

    void tick(float dt, double now, bool menuOpen);
    void render(bool cleanMode);
    void onUnload();
    void turnOffAll();

    SandboxBuildState& state() { return st_; }
    const SandboxBuildState& state() const { return st_; }

    // Sandbox actions
    void launchVehicleNow();
    void deleteAllSandboxSpawns();

    // Camera / Date
    void applyClockDate();
    void setFirstPerson(bool on);
    void setGhostObserver(bool on);
    void promptCustomTeleport();

    // Build 1.0.2.1 Heat Clearing (searches writable private memory on worker fiber)
    void clearHeatNow();
    void toggleHeatIcons(bool outfit, bool face, bool car);
    std::string heatStatus() const;

    // Build 1.0.2.1 Fix Game Weather (byte-verified 3-byte patch + season + stuck release)
    void setFixGameWeather(bool on);
    std::string fixWeatherStatus() const;

    // Build info
    std::string buildSupportText() const;

    static const std::vector<std::string>& seasonNames();

private:
    void updateTornado(Ped me, double now, float dt);
    void updateBlackHole(Ped me, double now, float dt);
    void updateTelekinesis(Ped me, bool menuOpen);
    void updateGunModes(Ped me, double now);
    void updateSuperPunch(Ped me, double now);
    void updateIgnitionAndChain(Ped me, double now);
    void updateGroundSlam(Ped me);
    void updateZombieMode(Ped me, double now);
    void updateFirstPersonAndGhost(Ped me, float dt, bool menuOpen);
    void updateWeatherFix(double now);
    bool applyWeatherTimedPatch(bool enable);
    void destroyFpCam();

    ConfigManager& cfg_;
    DataCatalog& cat_;
    UiRenderer& ui_;
    SandboxBuildState st_;

    // Tornado / Black hole / Vehicle gun
    Vector3 tornadoPos_{};
    bool tornadoInit_ = false;
    double nextTornado_ = 0.0;
    double nextBlackHole_ = 0.0;
    double nextVehGun_ = 0.0;
    double nextMiscGun_ = 0.0;
    double nextPunch_ = 0.0;
    double nextChain_ = 0.0;
    double nextZombie_ = 0.0;
    std::vector<Entity> spawns_;

    // Telekinesis
    Entity tkEnt_{};
    bool tkHolding_ = false;

    // Ground slam
    bool slamDropping_ = false;
    float slamPeakZ_ = 0.0f;

    // First person & ghost observer
    int fpCam_ = -1;
    Vector3 ghostPos_{};
    float ghostYaw_ = 0.0f, ghostPitch_ = 0.0f;
    bool ghostWasOn_ = false;

    // Heat clearing
    bool heatBusy_ = false;
    std::string heatMsg_ = "Ready (1.0.2.1)";

    // Fix Game Weather
    bool wfPatched_ = false;
    bool wfFailed_ = false;
    double wfNext_ = 0.0;
    double wfHeldSec_ = 0.0;
    uint64_t wfHeldKey_ = ~0ull;
    std::string wfMsg_ = "Off";
};

}  // namespace vf
