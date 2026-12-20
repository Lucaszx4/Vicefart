#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "types.h"
#include "ui_renderer.h"

namespace vf {

struct WeatherTypeInfo {
    const char* id;
    const char* label;
    int group;  // 0 Main, 1 Classic, 2 Winter, 3 Spring, 4 Summer, 5 Autumn, 6 Mission
};

struct FeatureState {
    // Player
    bool godMode = false;
    bool fastRegen = false;
    bool infiniteStamina = false;
    bool infiniteFocus = false;
    bool invisible = false;
    bool noRagdoll = false;
    bool noVehicleEjection = false;
    bool superRun = false;
    float runSpeedMul = 1.5f;
    bool superJump = false;
    float jumpHeight = 8.0f;
    bool jumpForward = false;
    bool explosiveLanding = false;
    bool freezePos = false;
    bool noclip = false;
    float noclipSpeed = 1.5f;
    int noclipAlphaPct = 60;

    // Wanted
    bool neverWanted = false;
    bool lockWanted = false;
    int wantedLevel = 0;
    bool policeIgnore = false;
    bool everyoneIgnore = false;

    // Vehicle
    bool spawnInside = true;
    bool deletePreviousVeh = true;
    bool vehGodMode = false;
    bool autoRepair = false;
    bool bulletproofTyres = false;
    bool vehGravity = true;
    int vehPowerIdx = 0;     // kPower[]
    int vehTopSpeedPct = 0;  // MODIFY_VEHICLE_TOP_SPEED %
    float vehGrip = 1.0f;    // Downforce 1x-5x
    int vehBrakeIdx = 0;     // Stock, 2x, 3x, 5x, 10x, Instant
    float vehJumpHeight = 3.0f;
    bool vehDoorsLocked = false;
    Vehicle lastSpawnedVeh{};

    // Weapons
    bool infiniteAmmo = false;
    bool noReload = false;
    bool oneHitKill = false;
    int impactMode = 0;  // 0 Off, 1 Explosive, 2 Incendiary, 3 Teleport, 4 Delete, 5 Force
    float explosionSize = 1.0f;
    bool explosionSound = true;

    // World & Weather
    int clockHour = 12;
    int clockMinute = 0;
    bool freezeClock = false;
    float timeScale = 1.0f;
    int gravityIndex = 0;
    int trafficDensityIdx = 4;  // Normal (1.0x)
    int pedDensityIdx = 4;
    bool pedsFlee = false;
    bool noRandomCops = false;
    bool freezeWorld = false;
    bool riotMode = false;
    bool riotIncludesPlayer = false;
    int clearRadiusIdx = 1;  // 50 m
    int clearWhatIdx = 0;    // Everything
    bool keepAreaClear = false;
    bool spareMissions = true;
    int rainIdx = 0;
    int windIdx = 0;
    int snowIdx = 0;
    bool keepWeather = false;
    int timecycleIndex = 0;

    // Sandbox toys
    bool forceField = false;
    float forceFieldRadius = 8.0f;
    float forceFieldStrength = 14.0f;
    bool gravityInverter = false;
    bool lowGravCars = false;
    bool carRain = false;
    bool pedRain = false;
    bool meteorShower = false;
    bool fireTrail = false;
    bool earthquake = false;
    float shockwaveRadius = 15.0f;
    float shockwaveStrength = 40.0f;

    // Freecam & recording
    bool freecam = false;
    float freecamSpeed = 1.5f;
    bool cleanMode = false;
};

class Features {
public:
    explicit Features(UiRenderer& ui);

    void tick(float dt, bool menuOpen);
    void fillSnapshot(HudSnapshot& snap, float fps);
    void onUnload();

    FeatureState& state() { return st_; }
    const FeatureState& state() const { return st_; }

    // Player actions
    void healPlayer();
    void giveArmourVest();
    std::string armourText();
    void cleanPlayer();
    void applyWantedLevel(int level);
    void clearWantedFull();
    void setNeverWanted(bool on);
    void setPoliceIgnore(bool on);
    void setEveryoneIgnore(bool on);
    void setNoRagdoll(bool on);
    void setNoEjection(bool on);
    void setNoclip(bool on);
    void addCash(int64_t amount);
    void addBankCash(int64_t amount);
    void runStoryCashCheat();
    void becomePedModel(uint64_t key, const std::string& label);
    void restoreOriginalCharacter();
    bool isTransformed() const { return originalPed_.valid(); }

    // Vehicle actions
    void spawnVehicleByKey(uint64_t key, const std::string& label);
    void repairVehicle();
    void applyTopSpeed();
    void toggleEngine(bool on);
    void setDoorsLocked(bool locked);
    void triggerVehicleJump();
    void boostVehicleForward(float speed);
    void flipVehicle();
    void deleteCurrentVehicle();
    void fitPoliceSirenParts();
    void maxUpgradeHint();
    int currentVehiclePartCount();

    // Weapon actions
    void giveWeaponByHash(uint32_t hash, const std::string& label);
    void applyLoadout(int presetIndex);
    void refillAllAmmo();

    // Teleport actions
    void teleportSafe(float x, float y, float z, const std::string& label, bool findGround = true);
    void teleportToWaypoint();
    void undoLastTeleport();
    bool canUndoTeleport() const { return hasUndoSpot_; }
    void nudgeForward(float dist);
    void nudgeVertical(float dz);
    Vector3 currentCoords();

    // World & Weather actions
    void applyClock(int hour, int minute);
    void setWeatherById(const char* id, const char* label);
    void clearWeather();
    void applyRain(int idx);
    void applyWind(int idx);
    void applySnow(int idx);
    void applyTimeScale(float scale);
    void applyGravity(int index);
    void applyTimecycle(int index);
    void clearAreaNow();
    void revealFullMap();
    void forceMissionFail();

    // Sandbox actions
    void triggerShockwave();
    void triggerEjectorSeat();
    void triggerDash();

    // Freecam
    void setFreecam(bool on);

    // Spawners
    void spawnPedByKey(uint64_t key, const std::string& label);
    void spawnObjectByKey(uint64_t key, const std::string& label);

    // Readouts
    int worldCount(int kind);
    int64_t moneyAmount(int which);

    // Static metadata tables
    static const std::vector<std::string>& powerNames();
    static const std::vector<std::string>& brakeNames();
    static const std::vector<std::string>& densityNames();
    static const std::vector<std::string>& clearRadiusNames();
    static const std::vector<std::string>& clearWhatNames();
    static const std::vector<std::string>& gravityNames();
    static const std::vector<std::string>& rainNames();
    static const std::vector<std::string>& windNames();
    static const std::vector<std::string>& snowNames();
    static const std::vector<std::string>& impactNames();
    static const std::vector<std::string>& timecycleNames();
    static const std::vector<std::string>& loadoutNames();
    static std::vector<WeatherTypeInfo> weatherTypes(int group);

private:
    void updateNoclip(Ped me, Entity veh, float dt, bool menuOpen);
    void updateFreecam(Ped me, float dt, bool menuOpen);
    void updateRunBoost(Ped p, float mult, float dt);
    void updateSuperJump(Ped p, float height, float dt);
    void updateRegen(Ped p, double now);
    void updateVehiclePhysics(Vehicle v);
    void updateWorld(Ped me, double now);
    void updateSandbox(Ped me, Vehicle v, double now);
    void handleWeaponShot();
    void clearAreaImpl(float radius, int what, bool notify, bool sweep);
    void releaseFrozenWorld();
    void stopRiot();
    void applyWeatherTc(const char* name, float strength);
    void clearWeatherTc();

    UiRenderer& ui_;
    FeatureState st_;

    // Tracking state
    bool godWasOn_ = false;
    bool invisWasOn_ = false;
    bool freezeWasOn_ = false;
    bool vehGodWasOn_ = false;
    bool noclipWasOn_ = false;
    bool slowedWasOn_ = false;
    bool noTrainsActive_ = false;
    bool teleportBusy_ = false;
    bool freecamActive_ = false;
    bool freecamScriptCam_ = false;
    int freecamHandle_ = -1;
    Vector3 freecamPos_{};
    Vector3 freecamStart_{};
    float freecamYaw_ = 0.0f;
    float freecamPitch_ = 0.0f;

    // Noclip
    Entity noclipEnt_{};
    Ped noclipPed_{};
    Vector3 noclipPos_{};
    Vector3 noclipLast_{};
    Entity noclipLandEnt_{};
    Ped noclipLandPed_{};
    double noclipLandUntil_ = 0.0;
    double noclipNextAlpha_ = 0.0;

    // Teleport Undo
    bool hasUndoSpot_ = false;
    Vector3 undoPos_{};
    float undoHeading_ = 0.0f;

    // Model changer
    Ped originalPed_{};

    // Super run & jump state
    Ped boostPed_{};
    float boostInteg_ = 0.0f, boostRamp_ = 0.0f, boostGround_ = 0.0f, boostSince_ = 99.0f;

    Ped jumpPed_{};
    bool jumpActive_ = false, jumpLifted_ = false, jumpTouched_ = false, jumpBlasted_ = false, jumpReadyAgain_ = false;
    float jumpInAir_ = 0.0f, jumpLanded_ = 0.0f, jumpTopZ_ = 0.0f, jumpUp_ = 0.0f, jumpFlight_ = 0.0f;
    float jumpHx_ = 0.0f, jumpHy_ = 0.0f, jumpDx_ = 0.0f, jumpDy_ = 0.0f;
    float jumpIx_ = 0.0f, jumpIy_ = 0.0f, jumpIz_ = 0.0f;
    Vector3 jumpLast_{};

    // Vehicle jump state
    bool vjumpOn_ = false, vjumpRose_ = false;
    Vehicle vjumpVeh_{};
    double vjumpT0_ = 0.0, vjumpNext_ = 0.0;
    float vjumpWant_ = 0.0f, vjumpZ0_ = 0.0f, vjumpAdded_ = 0.0f;
    int gripTimerMs_ = -1;
    int brakeTimerMs_ = -1;
    Vehicle lastSpeedVeh_{};

    // Regen state
    Ped regenPed_{};
    int regenLastHp_ = 0;
    double regenAfter_ = 0.0, regenNext_ = 0.0;

    // Weather state
    uint32_t weatherHash_ = 0;
    double weatherCheck_ = 0.0;
    uint32_t weatherTcHash_ = 0;
    int weatherTcIdx_ = -1;

    // World entities
    std::vector<Entity> frozenEntities_;
    std::vector<Ped> riotPeds_;

    // Timers
    double clockSec_ = 0.0;
    double nextSlow_ = 0.0;
    double nextWantedLock_ = 0.0;
    double nextAmmo_ = 0.0;
    double nextImpact_ = 0.0;
    double nextCash_ = 0.0;
    double nextClear_ = 0.0;
    double nextSweep_ = 0.0;
    double nextFreeze_ = 0.0;
    double nextRiot_ = 0.0;
    double nextField_ = 0.0;
    double nextInvert_ = 0.0;
    double nextCarRain_ = 0.0;
    double nextPedRain_ = 0.0;
    double nextMeteor_ = 0.0;
    double nextTrail_ = 0.0;
    double nextQuake_ = 0.0;
    double revealArmedUntil_ = 0.0;
    double missionFailArmedUntil_ = 0.0;
    bool revealingMap_ = false;
    int64_t cachedWallet_ = -1;
    Vector3 lastTrailPos_{};
};

}  // namespace vf
