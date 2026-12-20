#include "world_hooks.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <windows.h>
#include "game_helpers.h"
#include "main.h"
#include "natives.h"

namespace vf {

namespace {

constexpr int kUseDefaultGait = 535;
constexpr uint64_t kGetInterior = 0x376D4AEC811ACEE7ull;
constexpr uint64_t kGetPedCfgFlag = 0x40BE3B9CE6EC01B3ull;
constexpr uint64_t kSetPedCfgFlag = 0xA89B909E4BE89767ull;

// ---- Restricted Areas quick-bridge (forwards directly to Kerosene-derived restricted_port.cpp) ----
}  // namespace

// Forward decls to src/restricted_port.cpp (exact verified 1.0.2.1 detour bytes)
namespace restricted_port {
    void setFlags(bool on, bool weapons, bool attack, bool spare, bool cars);
    void apply();
    void tick(double now);
    void shutdown(bool processExit);
    std::string status();
}

WorldHooks::WorldHooks(UiRenderer& ui) : ui_(ui) {}

void WorldHooks::setIndoorSprint(bool on) {
    st_.indoorSprint = on;
    if (!on && indoorHeld_.valid() && game::exists(indoorHeld_)) {
        if (PED::GET_PED_CONFIG_FLAG(indoorHeld_, kUseDefaultGait)) {
            PED::SET_PED_CONFIG_FLAG(indoorHeld_, kUseDefaultGait, FALSE);
        }
        indoorHeld_ = Ped{};
    }
    ui_.pushToast("Sprint Indoors", on ? "Enabled (default gait indoors)." : "Disabled.", ToastKind::Info);
}

std::string WorldHooks::indoorSprintStatus() const {
    if (!game::isBuild1021()) return "N/A (1.0.2.1)";
    return st_.indoorSprint ? "On" : "Off";
}

void WorldHooks::applyRestricted() {
    restricted_port::setFlags(st_.restrictedOn, st_.restWeapons, st_.restAttack, st_.restSpareStory, st_.restStealCars);
    restricted_port::apply();
    ui_.pushToast("Restricted Areas", restricted_port::status(), st_.restrictedOn ? ToastKind::Success : ToastKind::Info);
}

std::string WorldHooks::restrictedStatus() const {
    return restricted_port::status();
}

void WorldHooks::tick(double now) {
    restricted_port::tick(now);

    if (!st_.indoorSprint) return;
    Ped me = game::me();
    if (!game::exists(me)) return;
    if (indoorHeld_.valid() && indoorHeld_ != me) {
        if (game::exists(indoorHeld_) && PED::GET_PED_CONFIG_FLAG(indoorHeld_, kUseDefaultGait)) {
            PED::SET_PED_CONFIG_FLAG(indoorHeld_, kUseDefaultGait, FALSE);
        }
        indoorHeld_ = Ped{};
    }
    if (!PED::IS_PED_ON_FOOT(me) || PED::IS_PED_DEAD_OR_DYING(me, TRUE)) {
        if (indoorHeld_.valid() && game::exists(indoorHeld_)) {
            PED::SET_PED_CONFIG_FLAG(indoorHeld_, kUseDefaultGait, FALSE);
            indoorHeld_ = Ped{};
        }
        return;
    }
    if (now < nextIndoor_) return;
    nextIndoor_ = now + 0.08;
    if (!game::nativeOk(kGetInterior) || !game::nativeOk(kGetPedCfgFlag) || !game::nativeOk(kSetPedCfgFlag)) return;
    int interior = INTERIOR::GET_INTERIOR_FROM_ENTITY(me);
    if (interior != 0) {
        if (!PED::GET_PED_CONFIG_FLAG(me, kUseDefaultGait)) {
            PED::SET_PED_CONFIG_FLAG(me, kUseDefaultGait, TRUE);
            indoorHeld_ = me;
        }
    } else if (indoorHeld_.valid()) {
        PED::SET_PED_CONFIG_FLAG(indoorHeld_, kUseDefaultGait, FALSE);
        indoorHeld_ = Ped{};
    }
}

void WorldHooks::turnOffAll() {
    setIndoorSprint(false);
    st_.restrictedOn = false;
    restricted_port::setFlags(false, st_.restWeapons, st_.restAttack, st_.restSpareStory, st_.restStealCars);
    restricted_port::apply();
}

void WorldHooks::onUnload() {
    if (indoorHeld_.valid() && game::exists(indoorHeld_)) {
        PED::SET_PED_CONFIG_FLAG(indoorHeld_, kUseDefaultGait, FALSE);
        indoorHeld_ = Ped{};
    }
    restricted_port::shutdown(false);
}

}  // namespace vf
