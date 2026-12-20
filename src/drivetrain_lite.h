#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "config.h"
#include "types.h"
#include "ui_renderer.h"

namespace vf {

struct DrivetrainState {
    bool enabled = false;
    bool manualMode = false;
    bool showTachHud = true;
    bool rangeSplitter = false;
    bool lowRange = false;
    bool splitHigh = false;
    float finalDriveMul = 1.0f;  // 0.70 .. 1.40
    int keyPreset = 0;           // 0 E/Q, 1 Numpad 9/7, 2 R/F, 3 +/-
};

class DrivetrainLite {
public:
    DrivetrainLite(ConfigManager& cfg, UiRenderer& ui);

    void tick(float dt, bool menuOpen);
    void render(bool cleanMode);
    void onUnload();
    void turnOffAll();

    DrivetrainState& state() { return st_; }
    const DrivetrainState& state() const { return st_; }

    void shiftUp();
    void shiftDown();
    void toggleNeutral();
    std::string statusText() const;

    static const std::vector<std::string>& keyPresetNames();

private:
    bool layoutOk();
    bool inspectCurrent(const Vehicle& v);
    void restoreGearbox();
    void holdStock();
    void letGoStock();

    ConfigManager& cfg_;
    UiRenderer& ui_;
    DrivetrainState st_;

    int layoutState_ = 0;  // 0 unchecked, 1 ok, -1 bad
    uintptr_t image_ = 0;

    // Active car gearbox pointers (re-validated every tick under SEH)
    Vehicle veh_{};
    uintptr_t box_ = 0;
    uintptr_t engine_ = 0;
    uintptr_t control_ = 0;
    uint32_t ecs_ = 0;
    int count_ = 0, first_ = 1, reverse_ = 0;
    bool cvt_ = false;
    int stockLo_ = 0, stockHi_ = 0;
    float stockFinal_ = 1.0f;
    bool touched_ = false;
    bool neutral_ = false;
    int wantedGear_ = 1;
    int curGear_ = 1;
    float rpm_ = 0.0f, idleRpm_ = 800.0f, redlineRpm_ = 7000.0f;
    bool validCar_ = false;
    std::string status_ = "Off";
    bool prevUp_ = false, prevDn_ = false, prevN_ = false, prevMode_ = false;
};

}  // namespace vf
