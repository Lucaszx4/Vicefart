#pragma once
#include <cstdint>
#include <string>
#include "types.h"
#include "ui_renderer.h"

namespace vf {

struct WorldHooksState {
    bool indoorSprint = false;
    bool restrictedOn = false;
    bool restWeapons = true;
    bool restAttack = true;
    bool restSpareStory = true;
    bool restStealCars = true;
};

class WorldHooks {
public:
    explicit WorldHooks(UiRenderer& ui);

    void tick(double now);
    void onUnload();
    void turnOffAll();

    WorldHooksState& state() { return st_; }
    const WorldHooksState& state() const { return st_; }

    void setIndoorSprint(bool on);
    void applyRestricted();
    std::string restrictedStatus() const;
    std::string indoorSprintStatus() const;

private:
    UiRenderer& ui_;
    WorldHooksState st_;
    Ped indoorHeld_{};
    double nextIndoor_ = 0.0;
};

}  // namespace vf
