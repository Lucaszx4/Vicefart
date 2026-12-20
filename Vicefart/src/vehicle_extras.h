#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "config.h"
#include "types.h"
#include "ui_renderer.h"

namespace vf {

struct SavedVehicleEntry {
    std::string name;
    uint64_t modelKey = 0;
    std::vector<uint32_t> parts;
};

struct VehiclePartInfo {
    uint32_t hash = 0;
    std::string name;
};

struct VehicleExtrasState {
    // Auto Drive
    int autoDriveStyle = 0;     // 0 Calm, 1 Fast, 2 Aggressive, 3 Off-Road
    int autoDriveSpeedKmh = 90;

    // Fun / tuning
    bool rainbowPaint = false;
    bool hornBoost = false;
    bool rocketBoost = false;
    bool engineFireProof = false;
    bool tankFireProof = false;
    bool noExplodeContact = false;
    bool sirenNoDriver = false;
    bool mutedSiren = false;
    float dirtLevel = 0.0f;
    int paintColorIdx = 0;

    // Fuel simulation
    bool fuelEnabled = false;
    bool infiniteFuel = true;
    float fuelPct = 100.0f;
    float fuelBurnRate = 1.0f;
};

class VehicleExtras {
public:
    VehicleExtras(ConfigManager& cfg, UiRenderer& ui);

    void init();
    void tick(float dt, double now, bool menuOpen);
    void turnOffAll();

    VehicleExtrasState& state() { return st_; }
    const VehicleExtrasState& state() const { return st_; }

    // Auto Drive
    void startAutoDriveWaypoint();
    void startAutoDriveWander();
    void stopAutoDrive(bool notify = true);
    bool isAutoDriving() const { return adActive_; }
    std::string autoDriveStatus() const;

    // Doors / Windows / Utility
    void openAllDoors();
    void shutAllDoors();
    void toggleDoor(int doorIdx, bool open);
    void rollDownAllWindows();
    void smashWindow(int idx);
    void applyDirtLevel(float level);
    void applyPaintPreset(int idx);
    void applyCarProtectionFlags();
    void removeTrackers();

    // Mod Shop (reads Kerosene vehicle_parts.txt / vehicle_model_parts.txt when available)
    void loadModCatalog(const std::string& modsDir);
    std::vector<VehiclePartInfo> compatiblePartsForCurrent();
    void addPartToCurrent(uint32_t hash, const std::string& name);
    void removePartFromCurrent(uint32_t hash, const std::string& name);
    void fullUpgradeCurrent();
    std::vector<VehiclePartInfo> installedPartsCurrent();

    // Saved Vehicles
    void loadSavedVehicles();
    void saveCurrentVehicle(const std::string& name);
    void spawnSavedVehicle(size_t idx);
    void deleteSavedVehicle(size_t idx);
    const std::vector<SavedVehicleEntry>& savedVehicles() const { return saved_; }

    // Fuel
    void refuel();

    static const std::vector<std::string>& autoDriveStyles();
    static const std::vector<std::string>& paintPresetNames();

private:
    void updateAutoDrive(Ped me, Vehicle v, double now);
    void updateFuel(Vehicle v, float dt);
    void giveAutoDriveTask(Ped me, Vehicle v);
    void saveSavedVehiclesFile() const;

    ConfigManager& cfg_;
    UiRenderer& ui_;
    VehicleExtrasState st_;

    // Auto Drive runtime
    bool adActive_ = false;
    bool adWander_ = false;
    bool adGpsOff_ = false;
    Vehicle adVeh_{};
    Vector3 adTarget_{};
    double adNext_ = 0.0;
    double adGraceUntil_ = 0.0;
    double adStillSince_ = -1.0;

    // Rainbow & boosts
    double nextRainbow_ = 0.0;
    int rainbowStep_ = 0;
    double nextHorn_ = 0.0;
    double nextRocket_ = 0.0;
    Vehicle lastFuelVeh_{};

    // Mod catalog
    bool modLoaded_ = false;
    std::unordered_map<uint32_t, std::string> partNames_;
    std::unordered_map<std::string, std::vector<uint32_t>> modelParts_;
    std::vector<SavedVehicleEntry> saved_;
};

}  // namespace vf
