#include "features.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "game_helpers.h"
#include "jobs.h"
#include "main.h"
#include "murmur3.h"
#include "natives.h"

namespace vf {

namespace {

struct Type { const char* id; const char* label; int group; };
#include "weather_types.inc"
constexpr int kWeatherCount = int(sizeof(kTypes) / sizeof(kTypes[0]));

constexpr float kPi = 3.14159265f;
constexpr float kDeg2Rad = 0.01745329252f;
constexpr float kRad2Deg = 57.2957795f;
constexpr float kG = 9.81f;
constexpr int kRagdollBlock = 0x3FFFF & ~(1 << 12);

// Native hashes used directly via vh::invoke (matching Kerosene 1.0.2.1 verified signatures)
constexpr uint64_t kGetSpeedVec = 0x95BE623A0D24F67Eull;
constexpr uint64_t kEveryoneIgnore = 0x76DA47ADCB9CF589ull;
constexpr uint64_t kPoliceIgnore = 0x3CDC5451252F7504ull;
constexpr uint64_t kSetWeatherType = 0x01F6A4A5A6E8B0E5ull;
constexpr uint64_t kTcTransition = 0x0B7E27F3006D85F6ull;
constexpr uint64_t kGetMaxAmmo = 0x85DF36CC23E9EDD3ull;
constexpr uint64_t kClearAreaFlags = 0x0B5C0583;
constexpr uint32_t kFogMap = 0x36548962u;

const float kPowerMul[] = {1.0f, 1.5f, 2.0f, 3.0f, 5.0f, 10.0f, 25.0f, 50.0f};
const float kBrakeMul[] = {1.0f, 2.0f, 3.0f, 5.0f, 10.0f, 0.0f};
const float kDensityVal[] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
const float kClearRad[] = {25.0f, 50.0f, 100.0f, 250.0f};
const char* const kRainMods[] = {
    nullptr, "w_mod_precip_0", "w_mod_precip_100_drizzle",
    "w_mod_precip_40_rain", "w_mod_precip_100_rain", "w_mod_precip_100_heavyrain"
};
const float kWindVal[] = {-1.0f, 0.0f, 3.0f, 6.0f, 9.0f, 12.0f};
const char* const kSnowWeathers[] = {nullptr, "am_drizzle", "am_drizzle", "am_rain", "am_heavyrain", "am_heavyrain"};
const float kSnowHail[] = {0.0f, 0.6f, 1.0f, 1.0f, 1.0f, 1.0f};

const uint32_t kPoliceSirenParts[] = {0x4FD248B1u, 0xE98F6CA0u, 0xECEABCD5u, 0x8B99F1D5u};

const struct { const char* name; uint32_t w[6]; } kLoadouts[] = {
    {"Assault", {0x5DD5E66Du, 0x298D4E30u, 0x5875B5DCu, 0xA96D4140u, 0x4969611Cu, 0xC24E18BFu}},
    {"Close Quarters", {0x2E40179Cu, 0x9B877501u, 0x5875B5DCu, 0xED6E6008u, 0x517AB3F0u, 0}},
    {"Marksman", {0xF6F083A9u, 0xACBF3E81u, 0x5875B5DCu, 0xA96D4140u, 0x6B992EEEu, 0x82ACE2D4u}},
    {"Heavy", {0xD1882243u, 0x1FEF3CBDu, 0x5875B5DCu, 0x40C2BFB8u, 0x027DF103u, 0x25EAE03Cu}},
};

inline float toRad(float v) { return game::rotIsDegrees() ? v * kDeg2Rad : v; }
inline float toDeg(float v) { return game::rotIsDegrees() ? v : v * kRad2Deg; }
inline float toGameRot(float deg) { return game::rotIsDegrees() ? deg : deg * kDeg2Rad; }

void pushEntity(const Entity& e, float fx, float fy, float fz) {
    ENTITY::APPLY_FORCE_TO_ENTITY(e, 1, game::vec(fx, fy, fz), game::vec(0, 0, 0),
                                  0, FALSE, TRUE, TRUE, FALSE, TRUE);
}

void setIgnoreDual(uint64_t nid, const Ped& p, bool on) {
    vh::invoke<void>(nid, p, on ? TRUE : FALSE);
    vh::invoke<void>(nid, game::playerIndex(), on ? TRUE : FALSE);
}

void holdUpPed(const Ped& p) {
    PED::SET_PED_CAN_RAGDOLL(p, FALSE);
    PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(p, FALSE);
    PED::SET_RAGDOLL_BLOCKING_FLAGS(p, kRagdollBlock);
}

void letGoPed(const Ped& p) {
    PED::SET_PED_CAN_RAGDOLL(p, TRUE);
    PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(p, TRUE);
    PED::CLEAR_RAGDOLL_BLOCKING_FLAGS(p, Hash(kRagdollBlock));
}

bool vehicleDamaged(const Vehicle& v) {
    float worst = std::min({VEHICLE::GET_VEHICLE_ENGINE_HEALTH(v),
                            VEHICLE::GET_VEHICLE_BODY_HEALTH(v),
                            VEHICLE::GET_VEHICLE_PETROL_TANK_HEALTH(v)});
    for (int t = 0; t < 8; ++t) {
        if (VEHICLE::IS_VEHICLE_TYRE_BURST(v, t, FALSE)) return true;
    }
    if (!(worst < 999.0f)) return false;
    return worst < 975.0f || ENTITY::GET_ENTITY_SPEED(v) > 1.0f;
}

void fillVitals(const Ped& p) {
    for (int i = 0; i < 6; ++i) {
        float mx = PED::VI_GET_PED_VITAL_MAX(p, i);
        if (mx > 0.0f) PED::VI_SET_PED_VITAL(p, mx, i);
    }
}

void fillWeaponAmmo(const Ped& p, uint32_t w) {
    Hash ammo = WEAPON::GET_PED_AMMO_TYPE_FROM_WEAPON(p, w);
    if (!ammo) return;
    int mx = 0;
    vh::invoke<uint64_t>(kGetMaxAmmo, p, &mx, w);
    if (mx <= 0) mx = 9999;
    WEAPON::SET_PED_AMMO_BY_TYPE(p, ammo, mx, 0);
}

}  // namespace

Features::Features(UiRenderer& ui) : ui_(ui) {}

const std::vector<std::string>& Features::powerNames() {
    static const std::vector<std::string> v = {"x1 (stock)", "x1.5", "x2", "x3", "x5", "x10", "x25", "x50"};
    return v;
}
const std::vector<std::string>& Features::brakeNames() {
    static const std::vector<std::string> v = {"Stock", "2x", "3x", "5x", "10x", "Instant"};
    return v;
}
const std::vector<std::string>& Features::densityNames() {
    static const std::vector<std::string> v = {"None", "x0.25", "x0.5", "x0.75", "Normal", "x1.5", "x2"};
    return v;
}
const std::vector<std::string>& Features::clearRadiusNames() {
    static const std::vector<std::string> v = {"25 m", "50 m", "100 m", "250 m"};
    return v;
}
const std::vector<std::string>& Features::clearWhatNames() {
    static const std::vector<std::string> v = {"Everything", "Peds", "Vehicles"};
    return v;
}
const std::vector<std::string>& Features::gravityNames() {
    static const std::vector<std::string> v = {"Normal", "Low", "Very Low", "None"};
    return v;
}
const std::vector<std::string>& Features::rainNames() {
    static const std::vector<std::string> v = {"Weather", "None", "Drizzle", "Light", "Rain", "Heavy"};
    return v;
}
const std::vector<std::string>& Features::windNames() {
    static const std::vector<std::string> v = {"Weather", "Calm", "Breeze", "Windy", "Strong", "Gale"};
    return v;
}
const std::vector<std::string>& Features::snowNames() {
    static const std::vector<std::string> v = {"Off", "Flurries", "Light", "Medium", "Heavy", "Blizzard"};
    return v;
}
const std::vector<std::string>& Features::impactNames() {
    static const std::vector<std::string> v = {"Off", "Explosive", "Incendiary", "Teleport Gun", "Delete Gun", "Force Gun"};
    return v;
}
const std::vector<std::string>& Features::timecycleNames() {
    static const std::vector<std::string> v = {"None", "Night Vision", "Cinema", "Heat Haze", "Overcast", "Warm Sunset"};
    return v;
}
const std::vector<std::string>& Features::loadoutNames() {
    static const std::vector<std::string> v = {"Assault", "Close Quarters", "Marksman", "Heavy"};
    return v;
}

std::vector<WeatherTypeInfo> Features::weatherTypes(int group) {
    std::vector<WeatherTypeInfo> out;
    for (int i = 0; i < kWeatherCount; ++i) {
        if (kTypes[i].group == group) {
            out.push_back({kTypes[i].id, kTypes[i].label, kTypes[i].group});
        }
    }
    return out;
}

void Features::fillSnapshot(HudSnapshot& snap, float fps) {
    snap.fps = fps;
    snap.godActive = st_.godMode;
    snap.noclipActive = st_.noclip;
    snap.walletCash = cachedWallet_;

    Ped me = game::me();
    if (game::exists(me)) {
        Vector3 c = game::coords(me);
        snap.x = c.x; snap.y = c.y; snap.z = c.z;
        snap.heading = game::heading(me);
        snap.wantedLevel = PLAYER::GET_PLAYER_WANTED_LEVEL(me);
        Vehicle v = game::currentVehicle();
        snap.inVehicle = v.valid();
        snap.speedMph = snap.inVehicle ? ENTITY::GET_ENTITY_SPEED(v) * 2.236936f : 0.0f;
    }
}

void Features::updateRunBoost(Ped p, float mult, float dt) {
    if (p != boostPed_) {
        boostPed_ = p;
        boostInteg_ = boostRamp_ = boostGround_ = 0.0f;
        boostSince_ = 99.0f;
    }
    dt = std::clamp(dt, 0.0f, 0.1f);
    boostSince_ += dt;
    PED::SET_PED_MOVE_RATE_OVERRIDE(p, std::min(mult, 1.15f));

    Vector3 v = vh::invoke<Vector3>(kGetSpeedVec, p, FALSE);
    float hs = std::hypot(v.x, v.y);
    bool air = ENTITY::IS_ENTITY_IN_AIR(p) || PED::IS_PED_FALLING(p) || PED::IS_PED_JUMPING(p);
    if (air || !PED::IS_PED_ON_FOOT(p) || PED::IS_PED_RAGDOLL(p) || PED::IS_PED_SWIMMING(p) ||
        PED::IS_PED_CLIMBING(p) || PED::IS_PED_VAULTING(p) || PED::IS_PED_DIVING(p) ||
        TASK::IS_PED_GETTING_UP(p) || st_.noclip) {
        boostInteg_ = boostRamp_ = 0.0f;
        if (air && boostSince_ < 0.6f && hs > boostGround_ + 0.5f && hs > 0.1f) {
            float k = boostGround_ / hs;
            ENTITY::SET_ENTITY_VELOCITY(p, game::vec(v.x * k, v.y * k, v.z));
        }
        return;
    }

    boostGround_ = hs;
    float base = TASK::IS_PED_SPRINTING(p) ? 7.0f
               : TASK::IS_PED_RUNNING(p)   ? 4.5f
               : TASK::IS_PED_WALKING(p)   ? 1.6f : 0.0f;
    if (mult <= 1.001f || base <= 0.0f || hs < 0.5f * base) {
        boostInteg_ = boostRamp_ = 0.0f;
        return;
    }

    float target = base * mult;
    boostGround_ = std::min(hs, target);
    float ff = (target - base) / 0.8f;
    boostInteg_ = std::clamp(boostInteg_ + 2.5f * (target - hs) * dt / 0.8f, -ff, 70.0f);
    boostRamp_ = std::min(1.0f, boostRamp_ + dt / 0.3f);
    float force = std::clamp((ff + boostInteg_) * boostRamp_, 0.0f, 70.0f);
    if (force <= 0.0f) return;

    Vector3 fw = ENTITY::GET_ENTITY_FORWARD_VECTOR(p);
    float lx = (v.x * fw.y - v.y * fw.x) / hs;
    float ly = (v.x * fw.x + v.y * fw.y) / hs;
    ENTITY::APPLY_FORCE_TO_ENTITY(p, 1, game::vec(lx * force, ly * force, 0.0f),
                                  game::vec(0, 0, 0), 0, TRUE, TRUE, TRUE, FALSE, TRUE);
    boostSince_ = 0.0f;
}

void Features::updateSuperJump(Ped p, float height, float dt) {
    if (p != jumpPed_) {
        jumpActive_ = jumpLifted_ = false;
        jumpPed_ = p;
    }
    dt = std::clamp(dt, 0.0f, 0.1f);
    if (!jumpActive_) {
        if (!PED::IS_PED_JUMPING(p) || !PED::IS_PED_ON_FOOT(p) || PED::IS_PED_SWIMMING(p) ||
            PED::IS_PED_CLIMBING(p) || PED::IS_PED_RAGDOLL(p) || st_.noclip || st_.freezePos || teleportBusy_) {
            return;
        }
        jumpActive_ = true; jumpLifted_ = false; jumpTouched_ = false;
        jumpBlasted_ = false; jumpReadyAgain_ = false;
        jumpInAir_ = jumpLanded_ = jumpFlight_ = 0.0f;
        jumpIx_ = jumpIy_ = jumpIz_ = 0.0f;
        Vector3 v0 = vh::invoke<Vector3>(kGetSpeedVec, p, FALSE);
        float h0 = std::hypot(v0.x, v0.y);
        Vector3 fw = ENTITY::GET_ENTITY_FORWARD_VECTOR(p);
        float hf = std::max(0.001f, std::hypot(fw.x, fw.y));
        jumpDx_ = h0 > 1.0f ? v0.x / h0 : fw.x / hf;
        jumpDy_ = h0 > 1.0f ? v0.y / h0 : fw.y / hf;
        jumpHx_ = jumpHy_ = 0.0f;
        jumpLast_ = game::coords(p);
        jumpTopZ_ = jumpLast_.z;
        ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, FALSE);
        holdUpPed(p);
    }

    if (st_.noclip || st_.freezePos || teleportBusy_ || !PED::IS_PED_ON_FOOT(p) || ENTITY::IS_ENTITY_DEAD(p)) {
        jumpActive_ = jumpLifted_ = false;
        if (!st_.godMode) { ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE); }
        if (!st_.noRagdoll) letGoPed(p);
        return;
    }

    bool air = ENTITY::IS_ENTITY_IN_AIR(p) || PED::IS_PED_FALLING(p);
    holdUpPed(p);

    if (!jumpLifted_) {
        if (!air) {
            if (!PED::IS_PED_JUMPING(p)) jumpActive_ = false;
            return;
        }
        jumpInAir_ += dt;
        Vector3 v = vh::invoke<Vector3>(kGetSpeedVec, p, FALSE);
        float up = std::sqrt(2.0f * kG * std::max(1.0f, height));
        if (st_.jumpForward) {
            jumpHx_ = jumpDx_ * up;
            jumpHy_ = jumpDy_ * up;
            ENTITY::SET_ENTITY_VELOCITY(p, game::vec(jumpHx_, jumpHy_, std::max(v.z, up)));
        } else {
            if (v.z < up) ENTITY::SET_ENTITY_VELOCITY(p, game::vec(v.x, v.y, up));
            if (std::hypot(v.x, v.y) > std::hypot(jumpHx_, jumpHy_)) { jumpHx_ = v.x; jumpHy_ = v.y; }
        }
        if (jumpInAir_ >= 0.06f) {
            jumpLifted_ = true;
            jumpUp_ = up;
            jumpFlight_ = 0.0f;
            jumpIx_ = jumpIy_ = jumpIz_ = 0.0f;
        }
        return;
    }

    Vector3 at = game::coords(p);
    if (air && !jumpTouched_) {
        jumpLanded_ = 0.0f;
        jumpTopZ_ = std::max(jumpTopZ_, at.z);
        Vector3 v = vh::invoke<Vector3>(kGetSpeedVec, p, FALSE);
        jumpFlight_ += dt;
        float ez = v.z < -25.0f ? 0.0f : (jumpUp_ - kG * jumpFlight_) - v.z;
        jumpIz_ = std::clamp(jumpIz_ + ez * dt, -35.0f, 35.0f);
        float fz = std::clamp(4.0f * ez + 12.0f * jumpIz_, -35.0f, 35.0f);
        pushEntity(p, 0.0f, 0.0f, fz);
        if (v.z < -25.0f) {
            float gz = 0.0f;
            if (game::groundZ(at, &gz) && at.z - gz < std::max(4.0f, -v.z * 0.25f) && at.z > gz - 1.0f) {
                ENTITY::SET_ENTITY_VELOCITY(p, game::vec(v.x, v.y, -4.0f));
            }
        }
        jumpLast_ = at;
        return;
    }

    jumpLast_ = at;
    if (air) return;
    jumpTouched_ = true;
    if (!PED::IS_PED_JUMPING(p)) jumpReadyAgain_ = true;
    else if (jumpReadyAgain_) { jumpActive_ = false; return; }

    if (!jumpBlasted_ && jumpLanded_ == 0.0f && st_.explosiveLanding && jumpTopZ_ - at.z >= 1.5f) {
        jumpBlasted_ = true;
        float h = std::clamp(height, 2.0f, 50.0f);
        float feet = at.z - 1.0f;
        float scale = 0.5f + h / 10.0f;
        FIRE::ADD_EXPLOSION(game::vec(at.x, at.y, feet), 0, scale, TRUE, FALSE, std::min(3.0f, 0.5f + h / 20.0f));
        int ring = h >= 8.0f ? std::min(8, 3 + int(h / 10.0f)) : 0;
        float r = 1.5f + h * 0.12f;
        for (int i = 0; i < ring; ++i) {
            float a = 2.0f * kPi * float(i) / float(ring);
            float x = at.x + r * std::cos(a);
            float y = at.y + r * std::sin(a);
            FIRE::ADD_EXPLOSION(game::vec(x, y, feet), 0, scale * 0.6f, FALSE, FALSE, 0.0f);
        }
    }
    if (jumpLanded_ == 0.0f && jumpTopZ_ - at.z >= 3.5f) {
        TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE);
        ENTITY::SET_ENTITY_VELOCITY(p, game::vec(0, 0, 0));
        jumpTopZ_ = at.z;
    }
    jumpLanded_ += dt;
    if (jumpLanded_ >= 1.0f) {
        jumpActive_ = jumpLifted_ = false;
        if (!st_.godMode) { ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE); }
        if (!st_.noRagdoll) letGoPed(p);
    }
}

void Features::updateRegen(Ped p, double now) {
    if (now < regenNext_) return;
    regenNext_ = now + 0.5;
    int hp = ENTITY::GET_ENTITY_HEALTH(p);
    int mx = ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE);
    if (p != regenPed_) { regenPed_ = p; regenLastHp_ = hp; }
    if (hp < regenLastHp_) regenAfter_ = now + 1.5;
    regenLastHp_ = hp;
    if (hp <= 0 || mx <= 0 || hp >= mx || now < regenAfter_ || PED::IS_PED_DEAD_OR_DYING(p, TRUE)) return;
    int next = std::min(mx, hp + std::max(1, mx / 25));
    ENTITY::SET_ENTITY_HEALTH(p, next, Entity{}, FALSE, FALSE);
    regenLastHp_ = next;
}

void Features::updateNoclip(Ped me, Entity veh, float dt, bool menuOpen) {
    if (!noclipWasOn_) {
        noclipEnt_ = veh.valid() ? veh : me;
        noclipPed_ = veh.valid() ? me : Ped{};
        noclipPos_ = noclipLast_ = game::coords(noclipEnt_);
        ENTITY::SET_ENTITY_COLLISION(noclipEnt_, FALSE, FALSE, FALSE);
        ENTITY::FREEZE_ENTITY_POSITION(noclipEnt_, TRUE);
        ENTITY::SET_ENTITY_INVINCIBLE(noclipEnt_, TRUE);
        if (st_.noclipAlphaPct > 0) {
            int alpha = int(255.0f * (1.0f - float(st_.noclipAlphaPct) / 100.0f) + 0.5f);
            ENTITY::SET_ENTITY_ALPHA(noclipEnt_, alpha, FALSE);
            if (noclipPed_.valid()) ENTITY::SET_ENTITY_ALPHA(noclipPed_, alpha, FALSE);
        }
        noclipWasOn_ = true;
    }

    if (!game::exists(noclipEnt_)) {
        noclipWasOn_ = false;
        st_.noclip = false;
        return;
    }

    Vector3 at = game::coords(noclipEnt_);
    if (game::dist(at, noclipLast_) > 3.0f) noclipPos_ = at;

    Vector3 gr = CAM::GET_GAMEPLAY_CAM_ROT(2);
    float yaw = toRad(gr.z);
    float pitch = toRad(gr.x);

    float fwd = 0.0f, side = 0.0f, up = 0.0f;
    if (!menuOpen && !ui_.isTypingSearch()) {
        if (GetAsyncKeyState('W') & 0x8000) fwd += 1.0f;
        if (GetAsyncKeyState('S') & 0x8000) fwd -= 1.0f;
        if (GetAsyncKeyState('D') & 0x8000) side += 1.0f;
        if (GetAsyncKeyState('A') & 0x8000) side -= 1.0f;
        if ((GetAsyncKeyState(VK_SPACE) & 0x8000) || (GetAsyncKeyState('E') & 0x8000)) up += 1.0f;
        if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState('Q') & 0x8000)) up -= 1.0f;
    }
    VhPad pad{};
    if (getPadState(&pad)) {
        auto stick = [](SHORT v) {
            float f = float(v) / 32767.0f;
            return std::fabs(f) < 0.18f ? 0.0f : f;
        };
        fwd += stick(pad.thumbLY);
        side += stick(pad.thumbLX);
        up += float(pad.rightTrigger) / 255.0f - float(pad.leftTrigger) / 255.0f;
    }
    fwd = std::clamp(fwd, -1.0f, 1.0f);
    side = std::clamp(side, -1.0f, 1.0f);
    up = std::clamp(up, -1.0f, 1.0f);

    float mult = ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 4.0f : 1.0f) *
                 ((GetAsyncKeyState(VK_MENU) & 0x8000) ? 0.25f : 1.0f);
    float spd = 10.0f * st_.noclipSpeed * mult * dt;

    Vector3 f = game::vec(-std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch));
    Vector3 r = game::vec(std::cos(yaw), std::sin(yaw), 0.0f);
    noclipPos_.x += (f.x * fwd + r.x * side) * spd;
    noclipPos_.y += (f.y * fwd + r.y * side) * spd;
    noclipPos_.z += (f.z * fwd + up) * spd;

    ENTITY::FREEZE_ENTITY_POSITION(noclipEnt_, TRUE);
    ENTITY::SET_ENTITY_COLLISION(noclipEnt_, FALSE, FALSE, FALSE);
    game::teleportImmediate(noclipEnt_, noclipPos_);
    ENTITY::SET_ENTITY_HEADING(noclipEnt_, yaw);
    noclipLast_ = game::coords(noclipEnt_);

    if (clockSec_ >= noclipNextAlpha_) {
        noclipNextAlpha_ = clockSec_ + 0.5;
        if (st_.noclipAlphaPct > 0) {
            int alpha = int(255.0f * (1.0f - float(st_.noclipAlphaPct) / 100.0f) + 0.5f);
            ENTITY::SET_ENTITY_ALPHA(noclipEnt_, alpha, FALSE);
            if (noclipPed_.valid()) ENTITY::SET_ENTITY_ALPHA(noclipPed_, alpha, FALSE);
        } else {
            ENTITY::RESET_ENTITY_ALPHA(noclipEnt_);
            if (noclipPed_.valid()) ENTITY::RESET_ENTITY_ALPHA(noclipPed_);
        }
        ENTITY::SET_ENTITY_INVINCIBLE(noclipEnt_, TRUE);
    }
}

void Features::updateFreecam(Ped me, float dt, bool menuOpen) {
    if (!freecamActive_) return;
    float fwd = 0.0f, side = 0.0f, up = 0.0f;
    if (!menuOpen && !ui_.isTypingSearch()) {
        if (GetAsyncKeyState('W') & 0x8000) fwd += 1.0f;
        if (GetAsyncKeyState('S') & 0x8000) fwd -= 1.0f;
        if (GetAsyncKeyState('D') & 0x8000) side += 1.0f;
        if (GetAsyncKeyState('A') & 0x8000) side -= 1.0f;
        if (GetAsyncKeyState(VK_SPACE) & 0x8000) up += 1.0f;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) up -= 1.0f;
    }
    VhPad pad{};
    if (!menuOpen && getPadState(&pad)) {
        auto stick = [](SHORT v) {
            float f = float(v) / 32767.0f;
            return std::fabs(f) < 0.18f ? 0.0f : f;
        };
        fwd += stick(pad.thumbLY);
        side += stick(pad.thumbLX);
        up += float(pad.rightTrigger) / 255.0f - float(pad.leftTrigger) / 255.0f;
    }
    fwd = std::clamp(fwd, -1.0f, 1.0f);
    side = std::clamp(side, -1.0f, 1.0f);
    up = std::clamp(up, -1.0f, 1.0f);
    Vector3 gr = CAM::GET_GAMEPLAY_CAM_ROT(2);
    freecamYaw_ = toDeg(gr.z);
    freecamPitch_ = toDeg(gr.x);
    float yawRad = freecamYaw_ * kDeg2Rad;
    float pitRad = freecamPitch_ * kDeg2Rad;
    float spd = 14.0f * st_.freecamSpeed * ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 3.5f : 1.0f) * dt;
    Vector3 f = game::vec(-std::sin(yawRad) * std::cos(pitRad), std::cos(yawRad) * std::cos(pitRad), std::sin(pitRad));
    Vector3 r = game::vec(std::cos(yawRad), std::sin(yawRad), 0.0f);
    freecamPos_.x += (f.x * fwd + r.x * side) * spd;
    freecamPos_.y += (f.y * fwd + r.y * side) * spd;
    freecamPos_.z += (f.z * fwd + up) * spd;

    if (freecamScriptCam_ && freecamHandle_ >= 0) {
        CAM::SET_CAM_COORD(freecamHandle_, freecamPos_, FALSE);
        CAM::SET_CAM_ROT(freecamHandle_, game::vec(toGameRot(freecamPitch_), 0.0f, toGameRot(freecamYaw_)), 2, FALSE);
    } else {
        ENTITY::SET_ENTITY_VISIBLE(me, FALSE);
        ENTITY::SET_ENTITY_COLLISION(me, FALSE, FALSE, FALSE);
        ENTITY::FREEZE_ENTITY_POSITION(me, TRUE);
        game::teleportImmediate(me, freecamPos_);
    }
}

void Features::updateVehiclePhysics(Vehicle v) {
    // Re-apply top speed modifier once when entering a new vehicle
    if (v != lastSpeedVeh_) {
        lastSpeedVeh_ = v;
        if (st_.vehTopSpeedPct != 0) VEHICLE::MODIFY_VEHICLE_TOP_SPEED(v, float(st_.vehTopSpeedPct));
    }

    // Power multiplier
    float pm = kPowerMul[std::clamp(st_.vehPowerIdx, 0, 7)];
    if (pm > 1.01f) VEHICLE::SET_VEHICLE_CHEAT_POWER_INCREASE(v, pm);

    // Grip / downforce
    if (st_.vehGrip > 1.01f) {
        int ms = MISC::GET_GAME_TIMER();
        int step = gripTimerMs_ < 0 ? 0 : ms - gripTimerMs_;
        gripTimerMs_ = ms;
        if (step > 0 && step <= 250 && game::isDriver() && !st_.noclip && !teleportBusy_) {
            float spd = ENTITY::GET_ENTITY_SPEED(v);
            if (spd >= 1.0f && !ENTITY::IS_ENTITY_IN_AIR(v) && !ENTITY::IS_ENTITY_IN_WATER(v) &&
                ENTITY::GET_ENTITY_UPRIGHT_VALUE(v) >= 0.35f && game::roadVehicle(v)) {
                float k = std::min(1.0f, spd / 20.0f);
                float dv = (st_.vehGrip - 1.0f) * kG * k * k * std::min(0.1f, float(step) / 1000.0f);
                ENTITY::APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS(v, 1, game::vec(0, 0, -dv), FALSE, TRUE, TRUE, FALSE);
            }
        }
    } else {
        gripTimerMs_ = -1;
    }

    // Brake Power
    if (st_.vehBrakeIdx > 0) {
        int ms = MISC::GET_GAME_TIMER();
        int step = brakeTimerMs_ < 0 ? 0 : ms - brakeTimerMs_;
        brakeTimerMs_ = ms;
        if (step > 0 && step <= 250 && game::isDriver() && !st_.noclip && !teleportBusy_ && !ui_.isOpen()) {
            VhPad pad{};
            bool braking = (getPadState(&pad) && pad.leftTrigger > 64) || ((GetAsyncKeyState('S') & 0x8000) != 0);
            if (braking && !ENTITY::IS_ENTITY_IN_AIR(v) && !ENTITY::IS_ENTITY_IN_WATER(v) &&
                game::roadVehicle(v)) {
                Vector3 vel = vh::invoke<Vector3>(kGetSpeedVec, v, FALSE);
                Vector3 fwd = ENTITY::GET_ENTITY_FORWARD_VECTOR(v);
                float ahead = vel.x * fwd.x + vel.y * fwd.y;
                float ground = std::hypot(vel.x, vel.y);
                if (ahead >= 1.0f && ground >= 1.0f) {
                    float mult = kBrakeMul[std::clamp(st_.vehBrakeIdx, 0, 5)];
                    float keep = 0.0f;
                    if (mult > 0.0f) {
                        float dv = (mult - 1.0f) * 8.0f * std::min(0.1f, float(step) / 1000.0f);
                        keep = std::max(0.0f, ground - dv) / ground;
                    }
                    ENTITY::SET_ENTITY_VELOCITY(v, game::vec(vel.x * keep, vel.y * keep, vel.z));
                }
            }
        }
    } else {
        brakeTimerMs_ = -1;
    }

    // Vehicle jump follow-up top-up
    if (vjumpOn_) {
        if (!game::exists(vjumpVeh_) || v != vjumpVeh_ || st_.noclip || teleportBusy_) {
            vjumpOn_ = false;
        } else {
            double t = clockSec_ - vjumpT0_;
            Vector3 vel = vh::invoke<Vector3>(kGetSpeedVec, vjumpVeh_, FALSE);
            if (vel.z > 0.2f * vjumpWant_) vjumpRose_ = true;
            if (t <= 0.25 && vjumpRose_) {
                float missing = (vjumpWant_ - kG * float(t)) - vel.z;
                float room = 0.5f * vjumpWant_ - vjumpAdded_;
                if (missing > 0.25f && room > 0.0f) {
                    float add = std::min(missing, room);
                    ENTITY::APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS(vjumpVeh_, 1, game::vec(0, 0, add),
                                                                 FALSE, FALSE, TRUE, FALSE);
                    vjumpAdded_ += add;
                }
            }
            if (t > 0.25 && (!vjumpRose_ || vel.z < 0.0f)) vjumpOn_ = false;
            if (t > 6.0) vjumpOn_ = false;
        }
    }
}

void Features::handleWeaponShot() {
    Vector3 at{};
    Entity e{};
    if (!game::aimHit(&at, &e)) return;
    Ped me = game::me();
    if (st_.oneHitKill && e.valid() && game::isPed(e) && e != me) {
        ENTITY::SET_ENTITY_HEALTH(e, 0, me, FALSE, FALSE);
    }
    if (st_.impactMode == 0) return;

    Vector3 mc = game::coords(me);
    float d = game::dist(at, mc);
    if ((st_.impactMode == 1 || st_.impactMode == 2) && d < 3.0f * std::max(1.0f, st_.explosionSize)) return;

    switch (st_.impactMode) {
        case 1:
            FIRE::ADD_EXPLOSION(at, 0, st_.explosionSize, st_.explosionSound ? TRUE : FALSE, FALSE, 1.0f);
            break;
        case 2:
            FIRE::START_SCRIPT_FIRE(at, 25.0f, Any(0), 1.0f, 0);
            break;
        case 3:
            teleportSafe(at.x, at.y, at.z + 1.0f, "Teleport Gun", false);
            break;
        case 4:
            if (e.valid() && e != me && e != game::currentVehicle()) {
                game::deleteEntity(e);
            }
            break;
        case 5:
            if (e.valid() && e != me) {
                Vector3 from = CAM::GET_GAMEPLAY_CAM_COORD();
                float dx = at.x - from.x, dy = at.y - from.y, dz = at.z - from.z;
                float l = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (l > 0.01f) {
                    float f = 60.0f / l;
                    pushEntity(e, dx * f, dy * f, dz * f + 10.0f);
                }
            }
            break;
        default: break;
    }
}

void Features::clearAreaImpl(float r, int what, bool notify, bool sweep) {
    Ped me = game::me();
    if (!game::exists(me)) return;
    Vector3 c = game::coords(me);
    Vehicle mine = game::currentVehicle();
    Vehicle last = PLAYER::GET_PLAYERS_LAST_VEHICLE();
    bool doPeds = (what != 2);
    bool doVehs = (what != 1);

    if (what == 0 && !sweep) {
        MISC::CLEAR_AREA(c, r, kClearAreaFlags);
        FIRE::STOP_FIRE_IN_RANGE(c, r);
        GRAPHICS::REMOVE_DECALS_IN_RANGE(c, r);
    }

    int delPeds = 0, delVehs = 0;
    auto isMission = [&](const Entity& e) {
        return st_.spareMissions && ENTITY::GET_ENTITY_POPULATION_TYPE(e) == 7;
    };

    if (doPeds) {
        for (Ped p : game::nearbyPeds(r, 128)) {
            if (p == me || p == originalPed_ || isMission(p)) continue;
            if (sweep && PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) continue;
            Entity ref = p;
            if (game::deleteEntity(ref)) ++delPeds;
        }
    }
    if (doVehs) {
        for (Vehicle v : game::nearbyVehicles(r, 96)) {
            if (v == mine || v == last || isMission(v)) continue;
            Entity ref = v;
            if (game::deleteEntity(ref)) ++delVehs;
        }
    }
    if (notify) {
        ui_.pushToast("Area Cleared",
                      "Removed " + std::to_string(delPeds) + " peds, " + std::to_string(delVehs) + " vehicles.",
                      ToastKind::Success);
    }
}

void Features::updateWorld(Ped me, double now) {
    if (std::fabs(st_.timeScale - 1.0f) > 0.001f) {
        MISC::SET_TIME_SCALE(st_.timeScale);
        slowedWasOn_ = true;
    } else if (slowedWasOn_) {
        MISC::SET_TIME_SCALE(1.0f);
        slowedWasOn_ = false;
    }

    if (st_.trafficDensityIdx != 4) {
        float d = kDensityVal[std::clamp(st_.trafficDensityIdx, 0, 6)];
        VEHICLE::SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(d);
        VEHICLE::SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(d);
        VEHICLE::SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(d);
    }
    if (st_.pedDensityIdx != 4) {
        float d = kDensityVal[std::clamp(st_.pedDensityIdx, 0, 6)];
        PED::SET_PED_DENSITY_MULTIPLIER_THIS_FRAME(d);
        PED::SET_SCENARIO_PED_DENSITY_MULTIPLIER_THIS_FRAME(d);
        PED::_SET_AMBIENT_PED_DENSITY_MULTIPLIER_THIS_FRAME(d);
    }
    if (st_.pedsFlee) PLAYER::SET_ALL_RANDOM_PEDS_FLEE_THIS_FRAME(me);

    bool noTraffic = (st_.trafficDensityIdx == 0);
    if (noTraffic != noTrainsActive_) {
        VEHICLE::SET_RANDOM_TRAINS(noTraffic ? FALSE : TRUE);
        VEHICLE::SET_RANDOM_BOATS(noTraffic ? FALSE : TRUE);
        noTrainsActive_ = noTraffic;
    }
    if (noTraffic) VEHICLE::SET_AMBIENT_VEHICLE_RANGE_MULTIPLIER_THIS_FRAME(0.0f);

    if (st_.keepAreaClear && now >= nextClear_) {
        nextClear_ = now + 1.5;
        clearAreaImpl(kClearRad[std::clamp(st_.clearRadiusIdx, 0, 3)], st_.clearWhatIdx, false, false);
    }
    if ((st_.trafficDensityIdx == 0 || st_.pedDensityIdx == 0) && !st_.keepAreaClear && now >= nextSweep_) {
        nextSweep_ = now + 1.0;
        clearAreaImpl(100.0f, (st_.trafficDensityIdx == 0 && st_.pedDensityIdx == 0) ? 0
                            : (st_.trafficDensityIdx == 0 ? 2 : 1), false, true);
    }

    if (st_.keepWeather && weatherHash_ && now >= weatherCheck_) {
        weatherCheck_ = now + 2.0;
        vh::invoke<void>(kSetWeatherType, weatherHash_, 1, 1, 0, 0.0f, 2, 0);
    }

    if (st_.freezeWorld && now >= nextFreeze_) {
        nextFreeze_ = now + 1.0;
        auto addF = [&](const Entity& e) {
            for (const Entity& f : frozenEntities_) if (f == e) return;
            ENTITY::FREEZE_ENTITY_POSITION(e, TRUE);
            frozenEntities_.push_back(e);
        };
        for (Ped p : game::nearbyPeds(80.0f, 64)) {
            if (p != originalPed_ && !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) addF(p);
        }
        for (Vehicle v : game::nearbyVehicles(80.0f, 48)) addF(v);
        frozenEntities_.erase(std::remove_if(frozenEntities_.begin(), frozenEntities_.end(),
                              [](const Entity& e) { return !game::exists(e); }), frozenEntities_.end());
    }

    if (st_.riotMode && now >= nextRiot_) {
        nextRiot_ = now + 2.0;
        auto peds = game::nearbyPeds(60.0f, 24);
        for (size_t i = 0; i < peds.size(); ++i) {
            Ped p = peds[i];
            if (p == originalPed_ || PED::IS_PED_DEAD_OR_DYING(p, TRUE)) continue;
            bool known = false;
            for (const Ped& r : riotPeds_) if (r == p) { known = true; break; }
            if (!known) {
                PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p, TRUE);
                riotPeds_.push_back(p);
            }
            Ped tgt{};
            if (st_.riotIncludesPlayer && (std::rand() % 4 == 0)) tgt = me;
            else if (peds.size() > 1) tgt = peds[(i + 1 + size_t(std::rand()) % (peds.size() - 1)) % peds.size()];
            if (tgt.valid() && tgt != p && !PED::IS_PED_IN_COMBAT(p, tgt)) {
                TASK::TASK_COMBAT_PED(p, tgt, 0, 0, 0, 0);
            }
        }
        riotPeds_.erase(std::remove_if(riotPeds_.begin(), riotPeds_.end(),
                        [](const Ped& p) { return !game::exists(p); }), riotPeds_.end());
    }
}

void Features::updateSandbox(Ped me, Vehicle mine, double now) {
    Vector3 mc = game::coords(me);

    if (st_.forceField && now >= nextField_) {
        nextField_ = now + 0.1;
        auto pushNear = [&](const Entity& e) {
            Vector3 p = game::coords(e);
            float d = game::dist(p, mc);
            if (d > st_.forceFieldRadius) return;
            float dx = p.x - mc.x, dy = p.y - mc.y;
            float l = std::hypot(dx, dy);
            if (l < 0.05f) { dx = 0.0f; dy = 1.0f; } else { dx /= l; dy /= l; }
            float k = st_.forceFieldStrength * (1.0f - 0.5f * std::min(1.0f, d / std::max(0.1f, st_.forceFieldRadius)));
            pushEntity(e, dx * k, dy * k, k * 0.2f);
        };
        for (Ped p : game::nearbyPeds(st_.forceFieldRadius, 32)) pushNear(p);
        for (Vehicle v : game::nearbyVehicles(st_.forceFieldRadius, 24)) pushNear(v);
    }

    if (st_.gravityInverter && now >= nextInvert_) {
        nextInvert_ = now + 0.18;
        for (Ped p : game::nearbyPeds(30.0f, 24)) pushEntity(p, 0.0f, 0.0f, 4.5f);
        for (Vehicle v : game::nearbyVehicles(30.0f, 20)) pushEntity(v, 0.0f, 0.0f, 3.2f);
    }

    if (st_.lowGravCars) {
        for (Vehicle v : game::nearbyVehicles(50.0f, 24)) {
            VEHICLE::SET_VEHICLE_GRAVITY(v, FALSE);
            pushEntity(v, 0.0f, 0.0f, -0.05f);
        }
        if (mine.valid()) {
            VEHICLE::SET_VEHICLE_GRAVITY(mine, FALSE);
            pushEntity(mine, 0.0f, 0.0f, -0.05f);
        }
    }

    if (st_.meteorShower && now >= nextMeteor_) {
        nextMeteor_ = now + 0.9;
        float ang = float(std::rand() % 360) * kDeg2Rad;
        float dist = 14.0f + float(std::rand() % 32);
        float x = mc.x + std::cos(ang) * dist;
        float y = mc.y + std::sin(ang) * dist;
        float gz = mc.z;
        game::groundZ(game::vec(x, y, mc.z), &gz);
        FIRE::ADD_EXPLOSION(game::vec(x, y, gz), 0, 2.0f, TRUE, FALSE, 0.6f);
    }

    if (st_.fireTrail && now >= nextTrail_) {
        if (game::dist(mc, lastTrailPos_) >= 2.2f) {
            nextTrail_ = now + 0.12;
            lastTrailPos_ = mc;
            FIRE::START_SCRIPT_FIRE(game::vec(mc.x, mc.y, mc.z - 0.8f), 6.0f, Any(0), 1.0f, 0);
        }
    }

    if (st_.earthquake && now >= nextQuake_) {
        nextQuake_ = now + 0.25;
        for (Vehicle v : game::nearbyVehicles(45.0f, 20)) {
            float sx = (float(std::rand() % 200) - 100.0f) * 0.04f;
            float sy = (float(std::rand() % 200) - 100.0f) * 0.04f;
            pushEntity(v, sx, sy, 1.8f);
        }
        for (Ped p : game::nearbyPeds(35.0f, 16)) {
            pushEntity(p, (float(std::rand() % 100) - 50.0f) * 0.06f,
                       (float(std::rand() % 100) - 50.0f) * 0.06f, 2.0f);
        }
    }

    if (st_.carRain && now >= nextCarRain_ && !jobs::busy()) {
        nextCarRain_ = now + 1.8;
        float ang = float(std::rand() % 360) * kDeg2Rad;
        float d = 12.0f + float(std::rand() % 28);
        Vector3 sp = game::vec(mc.x + std::cos(ang) * d, mc.y + std::sin(ang) * d, mc.z + 28.0f);
        uint64_t key = modelKey64("banshee");
        jobs::post("Car Rain", [sp, key] {
            Vehicle out{};
            if (spawnVehicle(key, sp, 0.0f, &out) && out.valid()) {
                ENTITY::SET_VEHICLE_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&out));
            }
        });
    }

    if (st_.pedRain && now >= nextPedRain_ && !jobs::busy()) {
        nextPedRain_ = now + 1.4;
        float ang = float(std::rand() % 360) * kDeg2Rad;
        float d = 8.0f + float(std::rand() % 20);
        Vector3 sp = game::vec(mc.x + std::cos(ang) * d, mc.y + std::sin(ang) * d, mc.z + 22.0f);
        uint64_t key = 0x6B13B6B43F959856ULL;
        jobs::post("Ped Rain", [sp, key] {
            Ped out{};
            if (spawnPed(key, sp, 0.0f, &out) && out.valid()) {
                ENTITY::SET_PED_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&out));
            }
        });
    }
}

void Features::tick(float dt, bool menuOpen) {
    clockSec_ += dt;
    double now = clockSec_;

    game::learnRotationUnits();

    if (now >= nextCash_) {
        cachedWallet_ = moneyGet(VH_MONEY_WALLET);
        nextCash_ = now + 0.75;
    }

    // Landing protection after exiting noclip
    if (noclipLandUntil_ > 0.0) {
        bool airborne = game::exists(noclipLandEnt_) && ENTITY::IS_ENTITY_IN_AIR(noclipLandEnt_);
        if (!airborne || now >= noclipLandUntil_) {
            if (game::exists(noclipLandEnt_) && !(noclipLandEnt_ == game::me() && st_.godMode)) {
                ENTITY::SET_ENTITY_INVINCIBLE(noclipLandEnt_, FALSE);
            }
            if (game::exists(noclipLandPed_) && !st_.godMode) {
                ENTITY::SET_ENTITY_INVINCIBLE(noclipLandPed_, FALSE);
            }
            noclipLandEnt_ = Entity{}; noclipLandPed_ = Ped{}; noclipLandUntil_ = 0.0;
        }
    }

    Ped me = game::me();
    if (!game::exists(me)) return;
    Vehicle veh = game::currentVehicle();

    // Per-frame movement & physics
    if (st_.superRun && !veh.valid() && !st_.noclip) {
        updateRunBoost(me, st_.runSpeedMul, dt);
    }
    if (st_.superJump) {
        updateSuperJump(me, st_.jumpHeight, dt);
    }
    if (st_.noRagdoll) {
        holdUpPed(me);
    }
    if (st_.noVehicleEjection && veh.valid()) {
        PED::SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE(me, 1);
    }
    if (st_.neverWanted) {
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(me);
        PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(me, TRUE);
    }
    if (st_.fastRegen) {
        updateRegen(me, now);
    }
    if (st_.freezePos && !st_.noclip && !freecamActive_) {
        ENTITY::FREEZE_ENTITY_POSITION(me, TRUE);
        freezeWasOn_ = true;
    } else if (freezeWasOn_ && !st_.noclip && !freecamActive_) {
        ENTITY::FREEZE_ENTITY_POSITION(me, FALSE);
        freezeWasOn_ = false;
    }

    if (st_.noclip) {
        updateNoclip(me, veh, dt, menuOpen);
    } else if (noclipWasOn_) {
        if (game::exists(noclipEnt_)) {
            ENTITY::RESET_ENTITY_ALPHA(noclipEnt_);
            ENTITY::SET_ENTITY_COLLISION(noclipEnt_, TRUE, TRUE, FALSE);
            if (!st_.freezePos) ENTITY::FREEZE_ENTITY_POSITION(noclipEnt_, FALSE);
            ENTITY::SET_ENTITY_VELOCITY(noclipEnt_, game::vec(0, 0, 0));
        }
        if (game::exists(noclipPed_)) ENTITY::RESET_ENTITY_ALPHA(noclipPed_);
        noclipLandEnt_ = noclipEnt_;
        noclipLandPed_ = noclipPed_;
        noclipLandUntil_ = now + 8.0;
        noclipEnt_ = Entity{}; noclipPed_ = Ped{}; noclipWasOn_ = false;
    }

    if (freecamActive_) {
        updateFreecam(me, dt, menuOpen);
    }

    // Weapons: shot impacts & infinite clip
    if (st_.noReload) WEAPON::SET_PED_INFINITE_AMMO_CLIP(me, TRUE);
    if ((st_.impactMode != 0 || st_.oneHitKill) && now >= nextImpact_ && PED::IS_PED_SHOOTING(me)) {
        nextImpact_ = now + 0.08;
        handleWeaponShot();
    }
    if (st_.infiniteAmmo && now >= nextAmmo_) {
        nextAmmo_ = now + 0.4;
        WEAPON::_REFILL_AMMO_IN_CURRENT_PED_WEAPON(me);
    }

    // Vehicle continuous handling
    if (veh.valid()) {
        updateVehiclePhysics(veh);
    }

    // World & Sandbox
    updateWorld(me, now);
    updateSandbox(me, veh, now);

    // Slow re-apply loop (500 ms) matching Kerosene
    if (now >= nextSlow_) {
        nextSlow_ = now + 0.5;
        if (st_.godMode) {
            ENTITY::SET_ENTITY_INVINCIBLE(me, TRUE);
            ENTITY::SET_ENTITY_CAN_BE_DAMAGED(me, FALSE);
            godWasOn_ = true;
        } else if (godWasOn_) {
            ENTITY::SET_ENTITY_INVINCIBLE(me, FALSE);
            ENTITY::SET_ENTITY_CAN_BE_DAMAGED(me, TRUE);
            godWasOn_ = false;
        }
        if (st_.invisible) {
            ENTITY::SET_ENTITY_VISIBLE(me, FALSE);
            invisWasOn_ = true;
        } else if (invisWasOn_) {
            ENTITY::SET_ENTITY_VISIBLE(me, TRUE);
            invisWasOn_ = false;
        }
        if (st_.neverWanted) PLAYER::SET_MAX_WANTED_LEVEL(0);
        if (st_.policeIgnore) setIgnoreDual(kPoliceIgnore, me, true);
        if (st_.everyoneIgnore) setIgnoreDual(kEveryoneIgnore, me, true);
        if (st_.policeIgnore || st_.everyoneIgnore) {
            for (Ped q : game::nearbyPeds(90.0f, 32)) {
                if (!PED::IS_PED_IN_COMBAT(q, me)) continue;
                if (st_.policeIgnore && !st_.everyoneIgnore &&
                    PED::GET_PED_RELATIONSHIP_GROUP_HASH(q) != joaat("COP")) continue;
                PED::_REMOVE_TARGET(q, me);
                TASK::CLEAR_PED_TASKS(q, FALSE, FALSE);
            }
        }
        if (st_.infiniteStamina) {
            PED::_RESTORE_PED_STAMINA(me, 100.0f);
            PED::_SET_STAMINA_DEPLETION_MULTIPLIER(me, 0.0f);
        }
        if (st_.infiniteFocus && PLAYER::IS_SPECIAL_ABILITY_ENABLED(me, 0)) {
            PLAYER::VI_CHARGE_SPECIAL_ABILITY(me, 0, 100.0f, TRUE, FALSE);
        }
        if (st_.noRandomCops) PED::SET_CREATE_RANDOM_COPS(FALSE);

        if (veh.valid()) {
            if (st_.vehGodMode) {
                ENTITY::SET_ENTITY_INVINCIBLE(veh, TRUE);
                ENTITY::SET_ENTITY_CAN_BE_DAMAGED(veh, FALSE);
                vehGodWasOn_ = true;
            } else if (vehGodWasOn_) {
                ENTITY::SET_ENTITY_INVINCIBLE(veh, FALSE);
                ENTITY::SET_ENTITY_CAN_BE_DAMAGED(veh, TRUE);
                vehGodWasOn_ = false;
            }
            if (st_.autoRepair && vehicleDamaged(veh)) {
                VEHICLE::SET_VEHICLE_FIXED(veh);
                VEHICLE::SET_VEHICLE_DIRT_LEVEL(veh, 0.0f);
            }
            if (st_.bulletproofTyres) VEHICLE::SET_VEHICLE_TYRES_CAN_BURST(veh, FALSE);
            if (!st_.vehGravity) VEHICLE::SET_VEHICLE_GRAVITY(veh, FALSE);
        }
    }

    if (st_.lockWanted && !st_.neverWanted && now >= nextWantedLock_) {
        nextWantedLock_ = now + 1.0;
        if (PLAYER::GET_PLAYER_WANTED_LEVEL(me) != st_.wantedLevel) {
            applyWantedLevel(st_.wantedLevel);
        }
    }
}

void Features::releaseFrozenWorld() {
    for (Entity& e : frozenEntities_) {
        if (game::exists(e)) ENTITY::FREEZE_ENTITY_POSITION(e, FALSE);
    }
    frozenEntities_.clear();
}

void Features::stopRiot() {
    for (Ped& p : riotPeds_) {
        if (game::exists(p)) {
            PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p, FALSE);
            TASK::CLEAR_PED_TASKS(p, FALSE, FALSE);
        }
    }
    riotPeds_.clear();
}

void Features::onUnload() {
    releaseFrozenWorld();
    stopRiot();
    if (freecamActive_) setFreecam(false);
    Ped me = game::me();
    if (game::exists(me)) {
        if (noclipWasOn_ && game::exists(noclipEnt_)) {
            ENTITY::RESET_ENTITY_ALPHA(noclipEnt_);
            ENTITY::SET_ENTITY_COLLISION(noclipEnt_, TRUE, TRUE, FALSE);
            ENTITY::FREEZE_ENTITY_POSITION(noclipEnt_, FALSE);
        }
        if (godWasOn_) { ENTITY::SET_ENTITY_INVINCIBLE(me, FALSE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(me, TRUE); }
        if (invisWasOn_) ENTITY::SET_ENTITY_VISIBLE(me, TRUE);
        if (freezeWasOn_) ENTITY::FREEZE_ENTITY_POSITION(me, FALSE);
        if (st_.noRagdoll) letGoPed(me);
        if (st_.neverWanted) { PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(me, FALSE); PLAYER::SET_MAX_WANTED_LEVEL(5); }
        if (st_.policeIgnore) setIgnoreDual(kPoliceIgnore, me, false);
        if (st_.everyoneIgnore) setIgnoreDual(kEveryoneIgnore, me, false);
        if (st_.noVehicleEjection) PED::SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE(me, 0);
    }
    if (noTrainsActive_) { VEHICLE::SET_RANDOM_TRAINS(TRUE); VEHICLE::SET_RANDOM_BOATS(TRUE); }
    if (st_.noRandomCops) PED::SET_CREATE_RANDOM_COPS(TRUE);
    if (st_.gravityIndex != 0) MISC::SET_GRAVITY_LEVEL(0);
    if (slowedWasOn_) MISC::SET_TIME_SCALE(1.0f);
    if (st_.timecycleIndex != 0) timecycleClear();
    clearWeatherTc();
}

// ---- Player Actions ----
void Features::healPlayer() {
    Ped p = game::me();
    if (!game::exists(p)) return;
    ENTITY::SET_ENTITY_HEALTH(p, ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE), Entity{}, FALSE, FALSE);
    fillVitals(p);
    PED::_RESTORE_PED_STAMINA(p, 100.0f);
    ui_.pushToast("Healed", "Health, stamina, and vitals restored.", ToastKind::Success);
}

void Features::giveArmourVest() {
    Ped p = game::me();
    if (!game::exists(p)) return;
    PED::_0x3A50383585BB93AA(p, int(joaat("standard_player_armour")));
    fillVitals(p);
    float mx = PED::VI_GET_PED_VITAL_MAX(p, 1);
    if (mx > 0.0f) {
        ui_.pushToast("Armour Filled", std::to_string(int(PED::VI_GET_PED_VITAL(p, 1))) + " / " + std::to_string(int(mx)), ToastKind::Success);
    } else {
        ui_.pushToast("Armour Profile Applied", "Equip a vest in Wardrobe if vital 1 stays 0.", ToastKind::Warning);
    }
}

std::string Features::armourText() {
    Ped p = game::me();
    if (!game::exists(p)) return "--";
    float mx = PED::VI_GET_PED_VITAL_MAX(p, 1);
    if (!(mx > 0.0f)) return "None";
    char b[32];
    std::snprintf(b, sizeof(b), "%.0f / %.0f", PED::VI_GET_PED_VITAL(p, 1), mx);
    return b;
}

void Features::cleanPlayer() {
    Ped p = game::me();
    if (!game::exists(p)) return;
    PED::CLEAR_PED_ENV_DIRT(p);
    PED::CLEAR_PED_WETNESS(p);
    WEAPON::CLEAR_PED_LAST_WEAPON_DAMAGE(p);
    ui_.pushToast("Cleaned", "Cleared dirt, wetness, and damage decals.", ToastKind::Success);
}

void Features::applyWantedLevel(int level) {
    Ped p = game::me();
    if (!game::exists(p)) return;
    level = std::clamp(level, 0, 6);
    st_.wantedLevel = level;
    PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    if (level == 6) {
        PLAYER::SET_MAX_WANTED_LEVEL(6);
        PLAYER::_SET_MAX_WANTED_LEVEL_2(20000);
    } else if (!st_.neverWanted) {
        PLAYER::SET_MAX_WANTED_LEVEL(5);
    }
    if (level > 0) PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL(p, level);
    ui_.pushToast("Wanted Level", "Set to " + std::to_string(level) + " star(s).", ToastKind::Info);
}

void Features::clearWantedFull() {
    st_.wantedLevel = 0;
    jobs::post("Clearing wanted level", [this] {
        Ped p = game::me();
        if (!game::exists(p)) return;
        int cap = PLAYER::GET_MAX_WANTED_LEVEL();
        PLAYER::SET_MAX_WANTED_LEVEL(0);
        PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, TRUE);
        double end = clockSec_ + 1.0;
        while (clockSec_ < end && game::exists(p)) {
            PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
            WAIT(0);
        }
        if (!st_.neverWanted) {
            PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, FALSE);
            PLAYER::SET_MAX_WANTED_LEVEL(cap > 0 ? std::min(cap, 5) : 5);
        }
        ui_.pushToast("Wanted Cleared", "Held at 0 stars for 1 s.", ToastKind::Success);
    });
}

void Features::setNeverWanted(bool on) {
    st_.neverWanted = on;
    Ped p = game::me();
    if (!game::exists(p)) return;
    if (on) {
        PLAYER::SET_MAX_WANTED_LEVEL(0);
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    } else {
        PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, FALSE);
        PLAYER::SET_MAX_WANTED_LEVEL(5);
    }
}

void Features::setPoliceIgnore(bool on) {
    st_.policeIgnore = on;
    Ped p = game::me();
    if (game::exists(p)) setIgnoreDual(kPoliceIgnore, p, on);
}

void Features::setEveryoneIgnore(bool on) {
    st_.everyoneIgnore = on;
    Ped p = game::me();
    if (game::exists(p)) setIgnoreDual(kEveryoneIgnore, p, on);
}

void Features::setNoRagdoll(bool on) {
    st_.noRagdoll = on;
    Ped p = game::me();
    if (game::exists(p)) {
        if (on) holdUpPed(p); else letGoPed(p);
    }
}

void Features::setNoEjection(bool on) {
    st_.noVehicleEjection = on;
    Ped p = game::me();
    if (game::exists(p) && !on) PED::SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE(p, 0);
}

void Features::setNoclip(bool on) {
    if (on && freecamActive_) setFreecam(false);
    st_.noclip = on;
    ui_.pushToast("Noclip", on ? "ON (WASD + Space/Ctrl, Shift x4)" : "OFF (landing protection 8 s)", ToastKind::Info);
}

void Features::addCash(int64_t amount) {
    jobs::post("Adding cash", [this, amount] {
        if (moneyAdd(VH_MONEY_WALLET, amount)) {
            cachedWallet_ = moneyGet(VH_MONEY_WALLET);
            ui_.pushToast("Story Cash", "Added $" + std::to_string(amount) + " to wallet.", ToastKind::Success);
        } else {
            ui_.pushToast("Story Cash", "Refused (check ViceHook.log).", ToastKind::Error);
        }
    });
}

void Features::addBankCash(int64_t amount) {
    jobs::post("Depositing to BuckMe", [this, amount] {
        if (moneyAdd(VH_MONEY_CHECKING, amount)) {
            ui_.pushToast("BuckMe Checking", "Deposited $" + std::to_string(amount) + ".", ToastKind::Success);
        } else {
            ui_.pushToast("BuckMe Checking", "Account unavailable or refused.", ToastKind::Warning);
        }
    });
}

void Features::runStoryCashCheat() {
    jobs::post("Running playercash", [this] {
        if (addStoryCash()) {
            cachedWallet_ = moneyGet(VH_MONEY_WALLET);
            ui_.pushToast("Story Cheat", "Ran playercash cheat.", ToastKind::Success);
        } else {
            ui_.pushToast("Story Cheat", "Unavailable right now.", ToastKind::Warning);
        }
    });
}

void Features::becomePedModel(uint64_t key, const std::string& label) {
    ui_.pushToast("Model Changer", "Switching to " + label + "...", ToastKind::Info);
    jobs::post("Changing model", [this, key, label] {
        Ped me = game::me();
        if (!game::exists(me)) return;
        Vector3 pos = game::coords(me);
        float h = game::heading(me);
        Vehicle v = game::currentVehicle();
        int seat = -2;
        if (v.valid()) {
            for (int s = -1; s < 8; ++s) {
                if (VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, s) == me) { seat = s; break; }
            }
        }
        Ped np{};
        if (!spawnPed(key, pos, h, &np) || !np.valid()) {
            ui_.pushToast("Model Failed", label, ToastKind::Error);
            return;
        }
        ENTITY::SET_ENTITY_VISIBLE(np, TRUE);
        if (!originalPed_.valid()) originalPed_ = me;
        if (game::changePlayerPed(np, true)) {
            if (seat >= -1 && game::exists(v)) PED::SET_PED_INTO_VEHICLE(np, v, seat);
            else { game::teleportImmediate(np, pos); ENTITY::SET_ENTITY_HEADING(np, h); }
            ENTITY::SET_ENTITY_VISIBLE(originalPed_, FALSE);
            ENTITY::SET_ENTITY_COLLISION(originalPed_, FALSE, FALSE, FALSE);
            ENTITY::FREEZE_ENTITY_POSITION(originalPed_, TRUE);
            ENTITY::SET_ENTITY_INVINCIBLE(originalPed_, TRUE);
            ui_.pushToast("Model Changed", "Now playing as " + label, ToastKind::Success);
        } else {
            game::deleteEntity(np);
            ui_.pushToast("Model Failed", "CHANGE_PLAYER_PED refused.", ToastKind::Error);
        }
    });
}

void Features::restoreOriginalCharacter() {
    if (!originalPed_.valid() || !game::exists(originalPed_)) {
        originalPed_ = Ped{};
        ui_.pushToast("Restore", "Already on original character.", ToastKind::Info);
        return;
    }
    jobs::post("Restoring character", [this] {
        Ped cur = game::me();
        Vector3 pos = game::coords(cur);
        float h = game::heading(cur);
        ENTITY::SET_ENTITY_VISIBLE(originalPed_, TRUE);
        ENTITY::SET_ENTITY_COLLISION(originalPed_, TRUE, TRUE, FALSE);
        ENTITY::FREEZE_ENTITY_POSITION(originalPed_, FALSE);
        if (!st_.godMode) ENTITY::SET_ENTITY_INVINCIBLE(originalPed_, FALSE);
        if (game::changePlayerPed(originalPed_, true)) {
            game::teleportImmediate(originalPed_, pos);
            ENTITY::SET_ENTITY_HEADING(originalPed_, h);
            if (game::exists(cur) && cur != originalPed_) game::deleteEntity(cur);
            originalPed_ = Ped{};
            ui_.pushToast("Restored", "Back to original story character.", ToastKind::Success);
        }
    });
}

// ---- Vehicle Actions ----
void Features::spawnVehicleByKey(uint64_t key, const std::string& label) {
    ui_.pushToast("Spawning", label + "...", ToastKind::Info);
    jobs::post("Spawning vehicle", [this, key, label] {
        Ped me = game::me();
        if (!game::exists(me)) return;
        Vehicle prev = game::currentVehicle();
        Vector3 pos = game::coords(me);
        Vector3 fwd = ENTITY::GET_ENTITY_FORWARD_VECTOR(me);
        float h = game::heading(me);
        // Spawn clear of current vehicle so nothing collides/explodes
        float offsetDist = prev.valid() ? 6.5f : 5.0f;
        pos.x += fwd.x * offsetDist;
        pos.y += fwd.y * offsetDist;

        Vehicle out{};
        if (!spawnVehicle(key, pos, h, &out) || !out.valid()) {
            ui_.pushToast("Spawn Failed", label + " (check ViceHook.log)", ToastKind::Error);
            return;
        }
        ENTITY::SET_ENTITY_VISIBLE(out, TRUE);
        if (st_.spawnInside) {
            PED::SET_PED_INTO_VEHICLE(me, out, -1);
        }
        if (st_.deletePreviousVeh && st_.lastSpawnedVeh.valid() && st_.lastSpawnedVeh != out &&
            game::exists(st_.lastSpawnedVeh)) {
            Entity old = st_.lastSpawnedVeh;
            game::deleteEntity(old);
        }
        st_.lastSpawnedVeh = out;
        Entity rel = out;
        ENTITY::SET_VEHICLE_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&rel));
        ui_.pushToast("Spawned Vehicle", label, ToastKind::Success);
    });
}

void Features::repairVehicle() {
    Vehicle v = game::currentVehicle();
    if (!v.valid()) return ui_.pushToast("No Vehicle", "Enter a vehicle first.", ToastKind::Warning);
    VEHICLE::SET_VEHICLE_FIXED(v);
    VEHICLE::SET_VEHICLE_DIRT_LEVEL(v, 0.0f);
    ui_.pushToast("Vehicle Restored", "Repaired and washed.", ToastKind::Success);
}

void Features::applyTopSpeed() {
    Vehicle v = game::currentVehicle();
    if (v.valid()) VEHICLE::MODIFY_VEHICLE_TOP_SPEED(v, float(st_.vehTopSpeedPct));
}

void Features::toggleEngine(bool on) {
    Vehicle v = game::currentVehicle();
    if (!v.valid()) return;
    VEHICLE::SET_VEHICLE_ENGINE_ON(v, on ? TRUE : FALSE, TRUE, FALSE);
    ui_.pushToast("Engine", on ? "Engine ON." : "Engine OFF.", ToastKind::Info);
}

void Features::setDoorsLocked(bool locked) {
    st_.vehDoorsLocked = locked;
    Vehicle v = game::currentVehicle();
    if (!v.valid()) return;
    VEHICLE::SET_VEHICLE_DOORS_LOCKED(v, locked ? 2 : 1);
    ui_.pushToast("Doors", locked ? "Locked." : "Unlocked.", ToastKind::Info);
}

void Features::triggerVehicleJump() {
    Vehicle v = game::currentVehicle();
    if (!v.valid()) return ui_.pushToast("Vehicle Jump", "Enter a vehicle first.", ToastKind::Warning);
    if (!game::isDriver()) return ui_.pushToast("Vehicle Jump", "Driver seat only.", ToastKind::Warning);
    if (ENTITY::IS_ENTITY_IN_AIR(v) || ENTITY::IS_ENTITY_IN_WATER(v)) return;
    float want = std::sqrt(2.0f * kG * std::clamp(st_.vehJumpHeight, 1.0f, 10.0f));
    vjumpOn_ = true; vjumpRose_ = false; vjumpVeh_ = v;
    vjumpT0_ = clockSec_; vjumpNext_ = clockSec_ + 1.0;
    vjumpWant_ = want; vjumpZ0_ = game::coords(v).z; vjumpAdded_ = 0.0f;
    ENTITY::APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS(v, 1, game::vec(0, 0, want), FALSE, FALSE, TRUE, FALSE);
}

void Features::boostVehicleForward(float speed) {
    Vehicle v = game::currentVehicle();
    if (!v.valid()) return ui_.pushToast("No Vehicle", "Enter a vehicle first.", ToastKind::Warning);
    VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, speed, FALSE);
    ui_.pushToast("Speed Boost", "Forward impulse applied.", ToastKind::Success);
}

void Features::flipVehicle() {
    Vehicle v = game::currentVehicle();
    if (!v.valid()) return;
    Vector3 p = game::coords(v);
    float h = game::heading(v);
    p.z += 1.2f;
    game::teleportImmediate(v, p);
    ENTITY::SET_ENTITY_HEADING(v, h);
    ui_.pushToast("Flipped", "Vehicle set upright.", ToastKind::Success);
}

void Features::deleteCurrentVehicle() {
    Vehicle v = game::currentVehicle();
    if (!v.valid()) return;
    Entity e = v;
    if (game::deleteEntity(e)) ui_.pushToast("Deleted", "Vehicle removed.", ToastKind::Info);
}

void Features::fitPoliceSirenParts() {
    Vehicle v = game::currentVehicle();
    if (!v.valid()) return ui_.pushToast("No Vehicle", "Enter a vehicle first.", ToastKind::Warning);
    int ok = 0;
    for (uint32_t part : kPoliceSirenParts) {
        if (addVehiclePart(v, part)) ++ok;
    }
    ui_.pushToast("Police Siren", std::to_string(ok) + " / 4 siren parts fitted.",
                  ok > 0 ? ToastKind::Success : ToastKind::Warning);
}

void Features::maxUpgradeHint() {
    Vehicle v = game::currentVehicle();
    if (!v.valid()) return ui_.pushToast("No Vehicle", "Enter a vehicle first.", ToastKind::Warning);
    st_.vehPowerIdx = 4;  // x5
    st_.vehTopSpeedPct = 40;
    st_.vehGrip = 2.5f;
    st_.vehBrakeIdx = 2;  // 3x
    st_.bulletproofTyres = true;
    VEHICLE::MODIFY_VEHICLE_TOP_SPEED(v, 40.0f);
    VEHICLE::SET_VEHICLE_FIXED(v);
    VEHICLE::SET_VEHICLE_DIRT_LEVEL(v, 0.0f);
    ui_.pushToast("Street Tune Applied", "Power x5, Top +40%, Grip 2.5x, Brake 3x.", ToastKind::Success);
}

int Features::currentVehiclePartCount() {
    Vehicle v = game::currentVehicle();
    if (!v.valid()) return -1;
    uint32_t parts[128] = {};
    return getVehicleParts(v, parts, 128);
}

// ---- Weapon Actions ----
void Features::giveWeaponByHash(uint32_t hash, const std::string& label) {
    jobs::post("Giving weapon", [this, hash, label] {
        Ped p = game::me();
        if (!game::exists(p)) return;
        if (!WEAPON::IS_WEAPON_VALID(hash)) {
            ui_.pushToast("Invalid Weapon", label, ToastKind::Warning);
            return;
        }
        if (giveWeapon(p, hash)) {
            fillWeaponAmmo(p, hash);
            WEAPON::SET_CURRENT_PED_WEAPON(p, hash, TRUE, 0, FALSE, FALSE, 0);
            ui_.pushToast("Weapon Equipped", label, ToastKind::Success);
        } else {
            ui_.pushToast("Give Failed", label + " (check ViceHook.log)", ToastKind::Error);
        }
    });
}

void Features::applyLoadout(int idx) {
    idx = std::clamp(idx, 0, 3);
    std::string nm = kLoadouts[idx].name;
    ui_.pushToast("Loadout", "Equipping " + nm + "...", ToastKind::Info);
    jobs::post("Equipping loadout", [this, idx, nm] {
        Ped p = game::me();
        if (!game::exists(p)) return;
        int ok = 0;
        for (uint32_t h : kLoadouts[idx].w) {
            if (!h || !WEAPON::IS_WEAPON_VALID(h)) continue;
            if (giveWeapon(p, h)) {
                fillWeaponAmmo(p, h);
                ++ok;
            }
        }
        if (kLoadouts[idx].w[0]) {
            WEAPON::SET_CURRENT_PED_WEAPON(p, kLoadouts[idx].w[0], TRUE, 0, FALSE, FALSE, 0);
        }
        ui_.pushToast("Loadout Ready", nm + " (" + std::to_string(ok) + " weapons)", ToastKind::Success);
    });
}

void Features::refillAllAmmo() {
    Ped p = game::me();
    if (!game::exists(p)) return;
    WEAPON::_REFILL_AMMO_IN_CURRENT_PED_WEAPON(p);
    ui_.pushToast("Ammo Refilled", "Current weapon refilled.", ToastKind::Success);
}

// ---- Teleport Actions (collision-streaming safe landing!) ----
Vector3 Features::currentCoords() {
    Ped p = game::me();
    return game::exists(p) ? game::coords(p) : Vector3{};
}

void Features::teleportSafe(float x, float y, float z, const std::string& label, bool findGround) {
    jobs::post("Teleporting", [this, x, y, z, label, findGround] {
        Entity e = game::mover();
        if (!game::exists(e)) return;

        undoPos_ = game::coords(e);
        undoHeading_ = game::heading(e);
        hasUndoSpot_ = true;

        teleportBusy_ = true;
        if (!st_.noclip) ENTITY::FREEZE_ENTITY_POSITION(e, TRUE);

        float destZ = z;
        if (findGround || std::fabs(z) < 0.01f) {
            const float heights[] = {40.0f, 140.0f, 8.0f, 280.0f, 450.0f, 650.0f, 850.0f};
            bool found = false;
            float gz = 0.0f;
            for (float h : heights) {
                Vector3 probe = game::vec(x, y, h);
                STREAMING::REQUEST_COLLISION_AT_COORD(probe);
                game::teleportImmediate(e, probe);
                double waitEnd = clockSec_ + 0.65;
                while (clockSec_ < waitEnd && game::exists(e)) {
                    STREAMING::REQUEST_COLLISION_AT_COORD(probe);
                    if (game::groundZ(probe, &gz)) {
                        found = true;
                        break;
                    }
                    WAIT(0);
                }
                if (found) break;
            }
            if (found) {
                float wz = gz;
                if (game::waterAt(x, y, gz, &wz)) gz = wz;
                destZ = gz + (game::isPed(e) ? 1.0f : 1.3f);
            } else {
                // Ground never streamed in: stay safe at origin!
                destZ = undoPos_.z;
                game::teleportImmediate(e, undoPos_);
                if (!st_.noclip && !st_.freezePos) ENTITY::FREEZE_ENTITY_POSITION(e, FALSE);
                teleportBusy_ = false;
                ui_.pushToast("Teleport Aborted", "No collision found at destination.", ToastKind::Warning);
                return;
            }
        }

        Vector3 dest = game::vec(x, y, destZ);
        STREAMING::REQUEST_COLLISION_AT_COORD(dest);
        game::teleportImmediate(e, dest);
        for (int i = 0; i < 15 && game::exists(e); ++i) {
            STREAMING::REQUEST_COLLISION_AT_COORD(dest);
            if (ENTITY::HAS_COLLISION_LOADED_AROUND_ENTITY(e)) break;
            WAIT(0);
        }
        if (!st_.noclip && !st_.freezePos) {
            ENTITY::FREEZE_ENTITY_POSITION(e, FALSE);
            ENTITY::SET_ENTITY_VELOCITY(e, game::vec(0, 0, 0));
        }
        teleportBusy_ = false;
        ui_.pushToast("Teleported", label, ToastKind::Success);
    });
}

void Features::teleportToWaypoint() {
    if (!HUD::IS_WAYPOINT_ACTIVE()) {
        ui_.pushToast("No Waypoint", "Set a waypoint on the map first.", ToastKind::Warning);
        return;
    }
    Vector3 wp = MAP::_GET_WAYPOINT_COORDS();
    teleportSafe(wp.x, wp.y, wp.z, "Map Waypoint", true);
}

void Features::undoLastTeleport() {
    if (!hasUndoSpot_) return ui_.pushToast("Undo Teleport", "No previous spot yet.", ToastKind::Warning);
    teleportSafe(undoPos_.x, undoPos_.y, undoPos_.z, "Previous Location", false);
}

void Features::nudgeForward(float dist) {
    Entity e = game::mover();
    if (!game::exists(e)) return;
    Vector3 p = game::coords(e);
    Vector3 f = ENTITY::GET_ENTITY_FORWARD_VECTOR(e);
    game::teleportImmediate(e, game::vec(p.x + f.x * dist, p.y + f.y * dist, p.z + f.z * dist));
}

void Features::nudgeVertical(float dz) {
    Entity e = game::mover();
    if (!game::exists(e)) return;
    Vector3 p = game::coords(e);
    game::teleportImmediate(e, game::vec(p.x, p.y, p.z + dz));
}

// ---- World & Weather Actions ----
void Features::applyClock(int hour, int minute) {
    st_.clockHour = std::clamp(hour, 0, 23);
    st_.clockMinute = std::clamp(minute, 0, 59);
    CLOCK::SET_CLOCK_TIME(st_.clockHour, st_.clockMinute, 0, FALSE);
}

void Features::setWeatherById(const char* id, const char* label) {
    weatherHash_ = joaat(id);
    weatherCheck_ = clockSec_ + 2.0;
    vh::invoke<void>(kSetWeatherType, weatherHash_, 1, 1, 0, 0.0f, 2, 0);
    ui_.pushToast("Weather", label, ToastKind::Info);
}

void Features::clearWeather() {
    weatherHash_ = 0;
    st_.keepWeather = false;
    MISC::CLEAR_OVERRIDE_WEATHER();
    MISC::CLEAR_WEATHER_TYPE_PERSIST();
    ui_.pushToast("Weather", "Handed back to game cycle.", ToastKind::Info);
}

void Features::applyWeatherTc(const char* name, float strength) {
    if (!game::nativeOk(kTcTransition)) return;
    weatherTcHash_ = joaat(name);
    vh::invoke<void>(kTcTransition, weatherTcHash_, 1.0f);
    GRAPHICS::SET_TIMECYCLE_MODIFIER_STRENGTH(strength);
    weatherTcIdx_ = GRAPHICS::GET_TIMECYCLE_MODIFIER_INDEX();
}

void Features::clearWeatherTc() {
    if (!weatherTcHash_) return;
    if (GRAPHICS::GET_TIMECYCLE_MODIFIER_INDEX() == weatherTcIdx_) {
        GRAPHICS::CLEAR_TIMECYCLE_MODIFIER();
    }
    weatherTcHash_ = 0;
    weatherTcIdx_ = -1;
}

void Features::applyRain(int idx) {
    st_.rainIdx = std::clamp(idx, 0, 5);
    if (st_.rainIdx == 0) clearWeatherTc();
    else applyWeatherTc(kRainMods[st_.rainIdx], 1.0f);
    ui_.pushToast("Rain", rainNames()[st_.rainIdx], ToastKind::Info);
}

void Features::applyWind(int idx) {
    st_.windIdx = std::clamp(idx, 0, 5);
    MISC::SET_WIND_SPEED(kWindVal[st_.windIdx]);
    ui_.pushToast("Wind", windNames()[st_.windIdx], ToastKind::Info);
}

void Features::applySnow(int idx) {
    st_.snowIdx = std::clamp(idx, 0, 5);
    if (st_.snowIdx == 0) {
        clearWeatherTc();
        ui_.pushToast("Snow", "Off", ToastKind::Info);
    } else {
        setWeatherById(kSnowWeathers[st_.snowIdx], snowNames()[st_.snowIdx].c_str());
        applyWeatherTc("w_mod_misc_hail", kSnowHail[st_.snowIdx]);
    }
}

void Features::applyTimeScale(float scale) {
    st_.timeScale = std::clamp(scale, 0.1f, 1.0f);
    MISC::SET_TIME_SCALE(st_.timeScale);
}

void Features::applyGravity(int index) {
    st_.gravityIndex = std::clamp(index, 0, 3);
    MISC::SET_GRAVITY_LEVEL(st_.gravityIndex);
    ui_.pushToast("Gravity", gravityNames()[st_.gravityIndex], ToastKind::Info);
}

void Features::applyTimecycle(int index) {
    static const char* kMods[] = {"", "EquipmentNightVision", "cinema", "heathaze", "overcast", "sunset"};
    index = std::clamp(index, 0, 5);
    st_.timecycleIndex = index;
    if (index == 0) {
        timecycleClear();
        ui_.pushToast("Timecycle", "Cleared.", ToastKind::Info);
    } else {
        BOOL ok = timecycleSet(joaat(kMods[index]), 0.85f);
        ui_.pushToast("Timecycle", ok ? timecycleNames()[index] : "Unavailable",
                      ok ? ToastKind::Success : ToastKind::Warning);
    }
}

void Features::clearAreaNow() {
    clearAreaImpl(kClearRad[std::clamp(st_.clearRadiusIdx, 0, 3)], st_.clearWhatIdx, true, false);
}

void Features::revealFullMap() {
    if (revealingMap_) return ui_.pushToast("Reveal Map", "Already running...", ToastKind::Info);
    if (clockSec_ > revealArmedUntil_) {
        revealArmedUntil_ = clockSec_ + 4.0;
        return ui_.pushToast("Confirm Reveal Map", "Select again within 4 s (permanent in save).", ToastKind::Warning);
    }
    revealArmedUntil_ = 0.0;
    revealingMap_ = true;
    ui_.pushToast("Revealing Map", "Clearing fog in background...", ToastKind::Info);
    jobs::post("Revealing map", [this] {
        int sent = 0;
        for (float y = -8700.0f; y <= 9600.0f; y += 50.0f) {
            for (float x = -10500.0f; x <= 3800.0f; x += 50.0f) {
                HUD::SET_MINIMAP_FOW_REVEAL_COORDINATE(game::vec(x, y, 0.0f), kFogMap);
                if ((++sent & 255) == 0) WAIT(0);
            }
        }
        MAP::_SET_MINIMAP_FOW_SHOULD_UPDATE(TRUE, kFogMap);
        revealingMap_ = false;
        ui_.pushToast("Map Revealed", "Open pause map to see all areas.", ToastKind::Success);
    });
}

void Features::forceMissionFail() {
    if (clockSec_ > missionFailArmedUntil_) {
        missionFailArmedUntil_ = clockSec_ + 3.0;
        return ui_.pushToast("Confirm Mission Fail", "Press again within 3 s.", ToastKind::Warning);
    }
    missionFailArmedUntil_ = 0.0;
    st_.godMode = false;
    Ped p = game::me();
    if (game::exists(p)) {
        ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE);
        ENTITY::SET_ENTITY_HEALTH(p, 0, Entity{}, FALSE, FALSE);
    }
}

// ---- Sandbox Actions ----
void Features::triggerShockwave() {
    Vector3 c = game::coords(game::me());
    int hit = 0;
    auto pushNear = [&](const Entity& e) {
        Vector3 p = game::coords(e);
        float d = game::dist(p, c);
        if (d > st_.shockwaveRadius) return;
        float dx = p.x - c.x, dy = p.y - c.y;
        float l = std::hypot(dx, dy);
        if (l < 0.05f) { dx = 0.0f; dy = 1.0f; } else { dx /= l; dy /= l; }
        float k = st_.shockwaveStrength * (1.0f - 0.5f * std::min(1.0f, d / std::max(0.1f, st_.shockwaveRadius)));
        pushEntity(e, dx * k, dy * k, k * 0.35f);
        ++hit;
    };
    for (Ped p : game::nearbyPeds(st_.shockwaveRadius, 48)) pushNear(p);
    for (Vehicle v : game::nearbyVehicles(st_.shockwaveRadius, 32)) pushNear(v);
    ui_.pushToast("Shockwave", "Launched " + std::to_string(hit) + " entities.", ToastKind::Success);
}

void Features::triggerEjectorSeat() {
    Ped me = game::me();
    Vehicle v = game::currentVehicle();
    if (!v.valid()) return ui_.pushToast("Ejector Seat", "Enter a vehicle first.", ToastKind::Warning);
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(me, FALSE, FALSE);
    Vector3 p = game::coords(v);
    game::teleportImmediate(me, game::vec(p.x, p.y, p.z + 2.2f));
    pushEntity(me, 0.0f, 0.0f, 28.0f);
    ui_.pushToast("Ejected!", "Launched skyward.", ToastKind::Success);
}

void Features::triggerDash() {
    Entity e = game::mover();
    if (!game::exists(e)) return;
    Vector3 d = game::rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2));
    pushEntity(e, d.x * 24.0f, d.y * 24.0f, 3.0f);
}

// ---- Freecam ----
void Features::setFreecam(bool on) {
    if (on && st_.noclip) setNoclip(false);
    st_.freecam = on;
    Ped me = game::me();
    if (on && game::exists(me)) {
        freecamStart_ = game::coords(me);
        freecamPos_ = CAM::GET_GAMEPLAY_CAM_COORD();
        Vector3 gr = CAM::GET_GAMEPLAY_CAM_ROT(2);
        freecamYaw_ = toDeg(gr.z);
        freecamPitch_ = toDeg(gr.x);
        freecamActive_ = true;
        freecamScriptCam_ = false;
        int cam = CAM::CREATE_CAMERA(joaat("DEFAULT_SCRIPTED_CAMERA"), FALSE);
        if (cam >= 0) {
            freecamHandle_ = cam;
            CAM::SET_CAM_ACTIVE(cam, TRUE);
            CAM::SET_CAM_COORD(cam, freecamPos_, FALSE);
            CAM::SET_CAM_ROT(cam, game::vec(toGameRot(freecamPitch_), 0.0f, toGameRot(freecamYaw_)), 2, FALSE);
            CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
            freecamScriptCam_ = true;
        }
        ui_.pushToast("Freecam", freecamScriptCam_ ? "Script camera active." : "Using noclip-style fallback.", ToastKind::Info);
    } else if (freecamActive_) {
        if (freecamScriptCam_ && freecamHandle_ >= 0) {
            CAM::SET_CAM_ACTIVE(freecamHandle_, FALSE);
            CAM::DESTROY_CAM(freecamHandle_, FALSE);
            CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
            freecamHandle_ = -1;
        } else if (game::exists(me)) {
            ENTITY::SET_ENTITY_VISIBLE(me, TRUE);
            ENTITY::SET_ENTITY_COLLISION(me, TRUE, TRUE, FALSE);
            ENTITY::FREEZE_ENTITY_POSITION(me, FALSE);
            game::teleportImmediate(me, freecamStart_);
        }
        freecamActive_ = false;
        freecamScriptCam_ = false;
    }
}

// ---- Spawners ----
void Features::spawnPedByKey(uint64_t key, const std::string& label) {
    ui_.pushToast("Spawning Ped", label + "...", ToastKind::Info);
    jobs::post("Spawning ped", [this, key, label] {
        Ped me = game::me();
        if (!game::exists(me)) return;
        Vector3 pos = game::coords(me);
        Vector3 fwd = ENTITY::GET_ENTITY_FORWARD_VECTOR(me);
        pos.x += fwd.x * 3.0f;
        pos.y += fwd.y * 3.0f;
        Ped out{};
        if (spawnPed(key, pos, game::heading(me) + kPi, &out) && out.valid()) {
            ENTITY::SET_ENTITY_VISIBLE(out, TRUE);
            ENTITY::SET_PED_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&out));
            ui_.pushToast("Spawned Ped", label, ToastKind::Success);
        } else {
            ui_.pushToast("Spawn Failed", label, ToastKind::Error);
        }
    });
}

void Features::spawnObjectByKey(uint64_t key, const std::string& label) {
    ui_.pushToast("Spawning Object", label + "...", ToastKind::Info);
    jobs::post("Spawning object", [this, key, label] {
        Ped me = game::me();
        if (!game::exists(me)) return;
        Vector3 pos = game::coords(me);
        Vector3 fwd = ENTITY::GET_ENTITY_FORWARD_VECTOR(me);
        pos.x += fwd.x * 3.0f;
        pos.y += fwd.y * 3.0f;
        Object out{};
        if (spawnObject(key, pos, &out) && out.valid()) {
            ENTITY::SET_ENTITY_VISIBLE(out, TRUE);
            ui_.pushToast("Spawned Object", label, ToastKind::Success);
        } else {
            ui_.pushToast("Spawn Failed", label, ToastKind::Error);
        }
    });
}

int Features::worldCount(int kind) {
    if (game::isPoolBroken(kind)) {
        if (kind == VH_WORLD_PEDS) return int(game::nearbyPeds(250.0f, 128).size());
        if (kind == VH_WORLD_VEHICLES) return int(game::nearbyVehicles(250.0f, 128).size());
        return 0;
    }
    return worldGetAll(kind, nullptr, 0);
}
int64_t Features::moneyAmount(int which) { return moneyGet(which); }

}  // namespace vf
