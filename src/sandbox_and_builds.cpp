#include "sandbox_and_builds.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <windows.h>
#include "game_helpers.h"
#include "jobs.h"
#include "main.h"
#include "natives.h"

namespace vf {

namespace {

constexpr uint32_t kHeatTiers[6] = {
    0xDCE6E966u, 0xB846A9F9u, 0x79899614u, 0x622EEB4Eu, 0x5D81EFFBu, 0x9326A70Cu
};
constexpr uint32_t kHeatTierTag = 0x6B1418B5u;
constexpr size_t kHeatPairOff = 0xC0, kHeatTierOff = 0xD0, kHeatRecSize = 0xD8;

// Weather fix 1.0.2.1 RVAs (from Kerosene weatherfix.cpp, verified against game_scarlett_master.exe)
constexpr uint32_t kWfForced = 0x0AB461CCu;
constexpr uint32_t kWfFrozen = 0x0AB461D0u;
constexpr uint32_t kWfOverride = 0x0AB46418u;
constexpr uint32_t kWfScripted = 0x0AB461E8u;
constexpr uint32_t kWfPatchRva = 0x03E95141u;
const uint8_t kWfOld[3] = {0x41, 0xB0, 0x01};
const uint8_t kWfNew[3] = {0x41, 0x88, 0xD8};
constexpr uint32_t kWfSets = 0x0AB46538u;
constexpr uint32_t kWfMission = 0x098F84A8u;
constexpr uint64_t kSetSeasonNative = 0xA1AFF1EBFAAD1345ull;

void pushEnt(const Entity& e, float fx, float fy, float fz) {
    ENTITY::APPLY_FORCE_TO_ENTITY(e, 1, game::vec(fx, fy, fz), game::vec(0, 0, 0),
                                  0, FALSE, TRUE, TRUE, FALSE, TRUE);
}

bool isHeatTier(uint32_t v) {
    for (uint32_t t : kHeatTiers) if (t == v) return true;
    return false;
}

bool safePeek(uintptr_t src, void* dst, size_t n) {
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(src), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool safeCas32(uintptr_t at, uint32_t want, uint32_t put) {
    __try {
        return uint32_t(InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(at), LONG(put), LONG(want))) == want;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int scanHeatChunk(uintptr_t p, size_t len, uint32_t* hits, int maxHits) {
    int n = 0;
    __try {
        const auto* d = reinterpret_cast<const uint32_t*>(p);
        for (size_t i = 0; i + 1 < len / 4 && n < maxHits; i += 2) {
            if (d[i + 1] == kHeatTierTag && isHeatTier(d[i])) hits[n++] = uint32_t(i * 4);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    return n;
}

bool checkHeatRecord(uintptr_t r, uint32_t* tierOut) {
    uint8_t b[kHeatRecSize];
    if (r < 0x10000 || !safePeek(r, b, sizeof(b))) return false;
    uint32_t head[2], pair[2], tier = 0, tag = 0;
    std::memcpy(head, b, 8);
    std::memcpy(pair, b + kHeatPairOff, 8);
    std::memcpy(&tier, b + kHeatTierOff, 4);
    std::memcpy(&tag, b + kHeatTierOff + 4, 4);
    if (head[1] != 1 || head[0] == 0 || head[0] > 255 ||
        pair[1] == 0 || pair[1] > pair[0] || pair[0] > 255 ||
        tag != kHeatTierTag || !isHeatTier(tier)) {
        return false;
    }
    if (tierOut) *tierOut = tier;
    return true;
}

bool patchBytesChecked(uintptr_t addr, const uint8_t* expected, const uint8_t* replacement, size_t len) {
    uint8_t cur[16] = {};
    if (len > sizeof(cur) || !safePeek(addr, cur, len)) return false;
    if (std::memcmp(cur, expected, len) != 0) return false;
    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(addr), len, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    __try {
        std::memcpy(reinterpret_cast<void*>(addr), replacement, len);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        VirtualProtect(reinterpret_cast<void*>(addr), len, oldProt, &oldProt);
        return false;
    }
    VirtualProtect(reinterpret_cast<void*>(addr), len, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(addr), len);
    return true;
}

inline float toRad(float v) { return game::rotIsDegrees() ? v * 0.01745329252f : v; }
inline float toGameRot(float deg) { return game::rotIsDegrees() ? deg : deg * 0.01745329252f; }

}  // namespace

SandboxAndBuilds::SandboxAndBuilds(ConfigManager& cfg, DataCatalog& cat, UiRenderer& ui)
    : cfg_(cfg), cat_(cat), ui_(ui) {}

const std::vector<std::string>& SandboxAndBuilds::seasonNames() {
    static const std::vector<std::string> v = {
        "Follow Story", "Early Winter", "Late Winter", "Early Spring",
        "Late Spring", "Early Summer", "Late Summer", "Early Autumn", "Late Autumn"
    };
    return v;
}

std::string SandboxAndBuilds::buildSupportText() const {
    return game::isBuild1021() ? "1.0.2.1 (Verified)" : "Other Build (Safe N/A)";
}

std::string SandboxAndBuilds::heatStatus() const { return heatMsg_; }
std::string SandboxAndBuilds::fixWeatherStatus() const { return wfMsg_; }

void SandboxAndBuilds::turnOffAll() {
    st_.tornado = false;
    st_.blackHole = false;
    st_.vehicleGun = false;
    st_.telekinesis = false;
    st_.superPunch = false;
    st_.ignitionTouch = false;
    st_.chainExplosions = false;
    st_.freezeGun = false;
    st_.gravityGun = false;
    st_.ragdollGun = false;
    st_.groundSlam = false;
    st_.zombieMode = false;
    tkHolding_ = false;
    tkEnt_ = Entity{};
    setFirstPerson(false);
    setGhostObserver(false);
    setFixGameWeather(false);
}

void SandboxAndBuilds::onUnload() {
    destroyFpCam();
    if (ghostWasOn_) setGhostObserver(false);
    if (wfPatched_) applyWeatherTimedPatch(false);
    deleteAllSandboxSpawns();
}

void SandboxAndBuilds::launchVehicleNow() {
    if (cat_.vehicles().empty()) return;
    uint64_t key = cat_.vehicles()[size_t(rand() % int(cat_.vehicles().size()))].key;
    jobs::post("Vehicle Gun", [this, key]() {
        if (!game::loadModel(key, 3500)) return;
        Vector3 cam = CAM::GET_FINAL_RENDERED_CAM_COORD();
        Vector3 dir = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
        Vector3 pos = game::vec(cam.x + dir.x * 6.0f, cam.y + dir.y * 6.0f, cam.z + dir.z * 6.0f);
        Vehicle v{};
        bool ok = spawnVehicle(key, pos, std::atan2(-dir.x, dir.y), &v) && game::exists(v);
        game::releaseModel(key);
        if (!ok) return;
        spawns_.push_back(v);
        if (spawns_.size() > 14) {
            Entity old = spawns_.front();
            spawns_.erase(spawns_.begin());
            game::deleteEntity(old);
        }
        pushEnt(v, dir.x * 75.0f, dir.y * 75.0f, dir.z * 75.0f + 6.0f);
    });
}

void SandboxAndBuilds::deleteAllSandboxSpawns() {
    int n = 0;
    for (Entity& e : spawns_) if (game::deleteEntity(e)) ++n;
    spawns_.clear();
    if (n > 0) ui_.pushToast("Sandbox", "Removed " + std::to_string(n) + " spawned vehicle(s).", ToastKind::Info);
}

void SandboxAndBuilds::applyClockDate() {
    CLOCK::SET_CLOCK_DATE(std::clamp(st_.clockDay, 1, 28),
                          std::clamp(st_.clockMonth - 1, 0, 11),
                          std::clamp(st_.clockYear, 2019, 2030));
    char b[64];
    std::snprintf(b, sizeof(b), "Date set to %04d-%02d-%02d", st_.clockYear, st_.clockMonth, st_.clockDay);
    ui_.pushToast("Calendar", b, ToastKind::Success);
}

void SandboxAndBuilds::destroyFpCam() {
    if (fpCam_ != -1) {
        CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
        CAM::SET_CAM_ACTIVE(fpCam_, FALSE);
        CAM::DESTROY_CAM(fpCam_, FALSE);
        fpCam_ = -1;
    }
}

void SandboxAndBuilds::setFirstPerson(bool on) {
    st_.firstPerson = on;
    if (!on) {
        destroyFpCam();
    } else if (st_.ghostObserver) {
        setGhostObserver(false);
    }
}

void SandboxAndBuilds::setGhostObserver(bool on) {
    st_.ghostObserver = on;
    if (on) {
        if (st_.firstPerson) setFirstPerson(false);
        ghostPos_ = CAM::GET_FINAL_RENDERED_CAM_COORD();
        Vector3 r = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
        ghostPitch_ = toRad(r.x);
        ghostYaw_ = toRad(r.z);
        int c = CAM::CREATE_CAMERA_WITH_PARAMS(0x5B289B21u, ghostPos_, r, 65.0f, TRUE, 2);
        if (c != 0 && c != -1) {
            fpCam_ = c;
            CAM::SET_CAM_ACTIVE(fpCam_, TRUE);
            CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
        }
        ghostWasOn_ = true;
        ui_.pushToast("Ghost Observer", "Free spectator camera active.", ToastKind::Success);
    } else {
        destroyFpCam();
        ghostWasOn_ = false;
    }
}

void SandboxAndBuilds::promptCustomTeleport() {
    ui_.openTextPrompt("Enter X, Y, Z coordinates (e.g. 1200, -500, 40):", "", [this](const std::string& txt) {
        std::string s = txt;
        for (char& c : s) if (c == ',' || c == ';') c = ' ';
        std::stringstream ss(s);
        float x = 0, y = 0, z = 0;
        if (!(ss >> x >> y)) {
            ui_.pushToast("Custom Teleport", "Need at least X and Y.", ToastKind::Warning);
            return;
        }
        bool hasZ = bool(ss >> z);
        if (!hasZ) z = 300.0f;
        jobs::post("Custom Teleport", [this, x, y, z, hasZ]() {
            Entity m = game::mover();
            float gz = z;
            if (!hasZ) {
                for (float pz : {50.0f, 150.0f, 300.0f, 600.0f}) {
                    game::teleportImmediate(m, game::vec(x, y, pz));
                    WAIT(120);
                    if (game::groundZ(game::vec(x, y, pz), &gz)) break;
                }
            }
            game::teleportImmediate(m, game::vec(x, y, gz + 0.8f));
            ui_.pushToast("Teleported", "Warped to custom XYZ.", ToastKind::Success);
        });
    }, 64);
}

void SandboxAndBuilds::clearHeatNow() {
    if (!game::isBuild1021()) {
        heatMsg_ = "N/A (1.0.2.1 only)";
        ui_.pushToast("Clear Heat", "Only supported on build 1.0.2.1.", ToastKind::Warning);
        return;
    }
    if (heatBusy_) {
        ui_.pushToast("Clear Heat", "Search already running...", ToastKind::Info);
        return;
    }
    heatBusy_ = true;
    heatMsg_ = "Scanning memory...";
    jobs::post("Clear Heat", [this]() {
        int cleared = 0, found = 0;
        uint32_t hits[64];
        uintptr_t at = 0x10000, limit = 0x200000000ull;
        double sliceStart = double(GetTickCount64()) / 1000.0;
        while (at < limit) {
            MEMORY_BASIC_INFORMATION mi{};
            if (!VirtualQuery(reinterpret_cast<const void*>(at), &mi, sizeof(mi))) break;
            uintptr_t end = reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
            if (end <= at) break;
            bool ok = (mi.State == MEM_COMMIT) && (mi.Type == MEM_PRIVATE) &&
                      (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) &&
                      !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS));
            if (ok) {
                for (uintptr_t p = at; p < end && p < limit; p += 0x10000) {
                    size_t len = size_t(std::min<uintptr_t>(0x10000, end - p));
                    int nh = scanHeatChunk(p, len, hits, 64);
                    for (int i = 0; i < nh; ++i) {
                        if (p + hits[i] < kHeatTierOff) continue;
                        uintptr_t rec = p + hits[i] - kHeatTierOff;
                        uint32_t tier = 0;
                        if (checkHeatRecord(rec, &tier)) {
                            ++found;
                            if (safeCas32(rec + kHeatTierOff, tier, 0)) ++cleared;
                        }
                    }
                    double now = double(GetTickCount64()) / 1000.0;
                    if (now - sliceStart >= 0.004) {
                        WAIT(0);
                        sliceStart = double(GetTickCount64()) / 1000.0;
                    }
                }
            }
            at = end;
        }
        heatBusy_ = false;
        char b[64];
        std::snprintf(b, sizeof(b), "Cleared %d/%d record(s)", cleared, found);
        heatMsg_ = b;
        ui_.pushToast("Clear Heat", cleared > 0 ? b : "No active heat record found.", cleared > 0 ? ToastKind::Success : ToastKind::Info);
    });
}

void SandboxAndBuilds::toggleHeatIcons(bool outfit, bool face, bool car) {
    if (!game::isBuild1021()) {
        ui_.pushToast("Heat Icons", "Only supported on build 1.0.2.1.", ToastKind::Warning);
        return;
    }
    if (heatBusy_) return;
    heatBusy_ = true;
    jobs::post("Heat Icons", [this, outfit, face, car]() {
        int wiped = 0;
        uint32_t hits[64];
        uintptr_t at = 0x10000, limit = 0x200000000ull;
        double slice = double(GetTickCount64()) / 1000.0;
        while (at < limit) {
            MEMORY_BASIC_INFORMATION mi{};
            if (!VirtualQuery(reinterpret_cast<const void*>(at), &mi, sizeof(mi))) break;
            uintptr_t end = reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
            if (end <= at) break;
            bool ok = (mi.State == MEM_COMMIT) && (mi.Type == MEM_PRIVATE) &&
                      (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) &&
                      !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS));
            if (ok) {
                for (uintptr_t p = at; p < end && p < limit; p += 0x10000) {
                    int nh = scanHeatChunk(p, size_t(std::min<uintptr_t>(0x10000, end - p)), hits, 64);
                    for (int i = 0; i < nh; ++i) {
                        if (p + hits[i] < kHeatTierOff) continue;
                        uintptr_t rec = p + hits[i] - kHeatTierOff;
                        if (!checkHeatRecord(rec, nullptr)) continue;
                        auto zeroRange = [&](size_t from, size_t to) {
                            for (size_t off = from; off < to; off += 4) {
                                uint32_t cur = 0;
                                if (safePeek(rec + off, &cur, 4) && cur != 0) safeCas32(rec + off, cur, 0);
                            }
                        };
                        if (face) zeroRange(0x10, 0x30);
                        if (outfit) zeroRange(0x30, 0x3C);
                        if (car) zeroRange(0x70, 0x78);
                        ++wiped;
                    }
                    if (double(GetTickCount64()) / 1000.0 - slice >= 0.004) {
                        WAIT(0);
                        slice = double(GetTickCount64()) / 1000.0;
                    }
                }
            }
            at = end;
        }
        heatBusy_ = false;
        ui_.pushToast("Heat Icons", wiped > 0 ? "Cleared description on " + std::to_string(wiped) + " record(s)." : "No heat record found.",
                      wiped > 0 ? ToastKind::Success : ToastKind::Info);
    });
}

bool SandboxAndBuilds::applyWeatherTimedPatch(bool enable) {
    if (!game::isBuild1021()) return false;
    uintptr_t addr = game::gameBase() + kWfPatchRva;
    if (enable) {
        if (wfPatched_) return true;
        if (patchBytesChecked(addr, kWfOld, kWfNew, 3)) { wfPatched_ = true; return true; }
        uint8_t cur[3] = {};
        if (safePeek(addr, cur, 3) && std::memcmp(cur, kWfNew, 3) == 0) return true;  // already patched by another mod
        wfFailed_ = true;
        return false;
    } else {
        if (!wfPatched_) return true;
        bool ok = patchBytesChecked(addr, kWfNew, kWfOld, 3);
        if (ok) wfPatched_ = false;
        return ok;
    }
}

void SandboxAndBuilds::setFixGameWeather(bool on) {
    st_.fixGameWeather = on;
    if (!on) {
        applyWeatherTimedPatch(false);
        wfMsg_ = "Off";
        return;
    }
    if (!game::isBuild1021()) {
        st_.fixGameWeather = false;
        wfMsg_ = "N/A (1.0.2.1 only)";
        ui_.pushToast("Fix Game Weather", "Requires build 1.0.2.1.", ToastKind::Warning);
        return;
    }
    bool ok = applyWeatherTimedPatch(true);
    wfMsg_ = ok ? "Active (1.0.2.1)" : "Active (patch skipped)";
    ui_.pushToast("Fix Game Weather", wfMsg_, ToastKind::Success);
}

void SandboxAndBuilds::updateWeatherFix(double now) {
    if (!st_.fixGameWeather || !game::isBuild1021() || now < wfNext_) return;
    wfNext_ = now + 1.0;
    uintptr_t base = game::gameBase();
    uint8_t mission = 0;
    safePeek(base + kWfMission, &mission, 1);
    if (mission) return;
    if (st_.fixWeatherLetGo) {
        int32_t forced = -1, ovr = -1, scr = -1;
        uint8_t frozen = 0;
        safePeek(base + kWfForced, &forced, 4);
        safePeek(base + kWfOverride, &ovr, 4);
        safePeek(base + kWfScripted, &scr, 4);
        safePeek(base + kWfFrozen, &frozen, 1);
        if (scr < 0 && (forced >= 0 || ovr >= 0 || frozen != 0)) {
            uint64_t key = (uint64_t(uint32_t(forced)) << 32) ^ uint32_t(ovr) ^ uint64_t(frozen);
            if (key != wfHeldKey_) { wfHeldKey_ = key; wfHeldSec_ = 0.0; }
            else {
                wfHeldSec_ += 1.0;
                if (wfHeldSec_ >= 180.0) {
                    MISC::CLEAR_OVERRIDE_WEATHER();
                    MISC::CLEAR_WEATHER_TYPE_PERSIST();
                    wfHeldSec_ = 0.0;
                    wfMsg_ = "Released stuck weather";
                }
            }
        } else {
            wfHeldSec_ = 0.0;
            wfHeldKey_ = ~0ull;
        }
    }
}

void SandboxAndBuilds::updateTornado(Ped me, double now, float /*dt*/) {
    if (!st_.tornado) { tornadoInit_ = false; return; }
    if (now < nextTornado_) return;
    nextTornado_ = now + 0.08;
    Vector3 c = game::coords(me);
    if (!tornadoInit_) {
        tornadoPos_ = game::vec(c.x + 22.0f, c.y + 12.0f, c.z);
        tornadoInit_ = true;
    }
    float ang = float(now * 0.45);
    tornadoPos_.x += std::cos(ang) * 0.65f;
    tornadoPos_.y += std::sin(ang) * 0.65f;
    tornadoPos_.z = c.z;
    if (game::dist(tornadoPos_, c) > 70.0f) {
        tornadoPos_ = game::vec(c.x + 25.0f, c.y, c.z);
    }
    auto apply = [&](const Entity& e) {
        if (!game::exists(e)) return;
        Vector3 p = game::coords(e);
        float dx = p.x - tornadoPos_.x, dy = p.y - tornadoPos_.y;
        float d = std::sqrt(dx * dx + dy * dy);
        if (d > 26.0f || d < 0.2f) return;
        float tx = -dy / d, ty = dx / d;
        float pull = (1.0f - d / 26.0f);
        pushEnt(e, tx * 16.0f - (dx / d) * 8.0f * pull, ty * 16.0f - (dy / d) * 8.0f * pull, 14.0f * pull);
    };
    for (const Ped& p : game::nearbyPeds(85.0f, 32)) apply(p);
    for (const Vehicle& v : game::nearbyVehicles(85.0f, 20)) apply(v);
}

void SandboxAndBuilds::updateBlackHole(Ped /*me*/, double now, float /*dt*/) {
    if (!st_.blackHole || now < nextBlackHole_) return;
    nextBlackHole_ = now + 0.08;
    Vector3 cam = CAM::GET_FINAL_RENDERED_CAM_COORD();
    Vector3 dir = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    Vector3 core = game::vec(cam.x + dir.x * 28.0f, cam.y + dir.y * 28.0f, cam.z + dir.z * 28.0f);
    auto pull = [&](Entity e) {
        if (!game::exists(e)) return;
        Vector3 p = game::coords(e);
        float dx = core.x - p.x, dy = core.y - p.y, dz = core.z - p.z;
        float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d > 42.0f) return;
        if (d < 2.5f) {
            if (ENTITY::GET_ENTITY_POPULATION_TYPE(e) != 7) game::deleteEntity(e);
            return;
        }
        float inv = 1.0f / d;
        float f = 14.0f + (1.0f - d / 42.0f) * 26.0f;
        pushEnt(e, dx * inv * f, dy * inv * f, dz * inv * f);
    };
    for (const Ped& p : game::nearbyPeds(60.0f, 28)) pull(p);
    for (const Vehicle& v : game::nearbyVehicles(60.0f, 18)) pull(v);
}

void SandboxAndBuilds::updateTelekinesis(Ped me, bool menuOpen) {
    if (!st_.telekinesis || menuOpen || ui_.isTypingSearch()) {
        tkHolding_ = false;
        tkEnt_ = Entity{};
        return;
    }
    bool grab = (GetAsyncKeyState('E') & 0x8000) != 0;
    if (grab && !tkHolding_) {
        Vector3 at{};
        Entity hit{};
        if (game::aimHit(&at, &hit) && game::exists(hit) && hit != me) {
            tkEnt_ = hit;
            tkHolding_ = true;
        }
    } else if (!grab && tkHolding_) {
        if (game::exists(tkEnt_)) {
            Vector3 d = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
            pushEnt(tkEnt_, d.x * 55.0f, d.y * 55.0f, d.z * 55.0f + 4.0f);
        }
        tkHolding_ = false;
        tkEnt_ = Entity{};
    }
    if (tkHolding_ && game::exists(tkEnt_)) {
        Vector3 cam = CAM::GET_FINAL_RENDERED_CAM_COORD();
        Vector3 d = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
        game::teleportImmediate(tkEnt_, game::vec(cam.x + d.x * 9.0f, cam.y + d.y * 9.0f, cam.z + d.z * 9.0f));
    }
}

void SandboxAndBuilds::updateGunModes(Ped me, double now) {
    if (!PED::IS_PED_SHOOTING(me)) return;
    if (st_.vehicleGun && now >= nextVehGun_) {
        nextVehGun_ = now + 0.35;
        launchVehicleNow();
    }
    if ((st_.freezeGun || st_.gravityGun || st_.ragdollGun) && now >= nextMiscGun_) {
        nextMiscGun_ = now + 0.12;
        Vector3 at{};
        Entity hit{};
        if (!game::aimHit(&at, &hit) || !game::exists(hit) || hit == me) return;
        if (st_.freezeGun) ENTITY::FREEZE_ENTITY_POSITION(hit, TRUE);
        if (st_.gravityGun) { ENTITY::SET_ENTITY_HAS_GRAVITY(hit, FALSE); pushEnt(hit, 0, 0, 12.0f); }
        if (st_.ragdollGun && game::isPed(hit)) {
            Vector3 d = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
            pushEnt(hit, d.x * 18.0f, d.y * 18.0f, 8.0f);
        }
    }
}

void SandboxAndBuilds::updateSuperPunch(Ped me, double now) {
    if (!st_.superPunch || now < nextPunch_ || game::currentVehicle().valid()) return;
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) return;
    nextPunch_ = now + 0.25;
    for (const Ped& p : game::nearbyPeds(4.0f, 10)) {
        if (ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(p, me, TRUE, FALSE)) {
            Vector3 d = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
            pushEnt(p, d.x * 38.0f, d.y * 38.0f, 14.0f);
            ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(p);
        }
    }
    for (const Vehicle& v : game::nearbyVehicles(5.0f, 8)) {
        if (ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(v, me, TRUE, FALSE)) {
            Vector3 d = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
            pushEnt(v, d.x * 32.0f, d.y * 32.0f, 10.0f);
            ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(v);
        }
    }
}

void SandboxAndBuilds::updateIgnitionAndChain(Ped me, double now) {
    if (st_.ignitionTouch) {
        Vector3 c = game::coords(me);
        for (const Ped& p : game::nearbyPeds(2.4f, 6)) {
            if (!FIRE::IS_ENTITY_ON_FIRE(p) && game::dist(game::coords(p), c) < 2.2f) {
                FIRE::START_ENTITY_FIRE(p, 0.0f, 0, 0);
            }
        }
    }
    if (st_.chainExplosions && now >= nextChain_) {
        nextChain_ = now + 0.45;
        auto vs = game::nearbyVehicles(60.0f, 20);
        for (const Vehicle& v : vs) {
            if (VEHICLE::GET_VEHICLE_ENGINE_HEALTH(v) > -50.0f) continue;
            Vector3 vp = game::coords(v);
            for (const Vehicle& o : vs) {
                if (o == v || VEHICLE::GET_VEHICLE_ENGINE_HEALTH(o) <= -50.0f) continue;
                if (game::dist(game::coords(o), vp) < 12.0f) {
                    VEHICLE::EXPLODE_VEHICLE(o, TRUE, FALSE, me);
                }
            }
        }
    }
}

void SandboxAndBuilds::updateGroundSlam(Ped me) {
    if (!st_.groundSlam || game::currentVehicle().valid()) { slamDropping_ = false; return; }
    bool inAir = ENTITY::IS_ENTITY_IN_AIR(me) != FALSE;
    Vector3 c = game::coords(me);
    if (inAir) {
        if (c.z > slamPeakZ_) slamPeakZ_ = c.z;
        if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) && !slamDropping_) {
            slamDropping_ = true;
            pushEnt(me, 0.0f, 0.0f, -36.0f);
        }
    } else {
        if (slamDropping_ && slamPeakZ_ - c.z > 2.5f) {
            for (const Ped& p : game::nearbyPeds(16.0f, 20)) {
                Vector3 q = game::coords(p);
                float dx = q.x - c.x, dy = q.y - c.y, l = std::max(0.2f, std::sqrt(dx * dx + dy * dy));
                pushEnt(p, (dx / l) * 32.0f, (dy / l) * 32.0f, 12.0f);
            }
            for (const Vehicle& v : game::nearbyVehicles(16.0f, 12)) {
                Vector3 q = game::coords(v);
                float dx = q.x - c.x, dy = q.y - c.y, l = std::max(0.2f, std::sqrt(dx * dx + dy * dy));
                pushEnt(v, (dx / l) * 26.0f, (dy / l) * 26.0f, 9.0f);
            }
            FIRE::ADD_EXPLOSION(game::vec(c.x, c.y, c.z - 5.0f), 2, 0.4f, TRUE, TRUE, 1.0f);
        }
        slamDropping_ = false;
        slamPeakZ_ = c.z;
    }
}

void SandboxAndBuilds::updateZombieMode(Ped me, double now) {
    if (!st_.zombieMode || now < nextZombie_) return;
    nextZombie_ = now + 2.0;
    for (const Ped& p : game::nearbyPeds(45.0f, 16)) {
        if (PED::IS_PED_DEAD_OR_DYING(p, TRUE)) continue;
        WEAPON::_REMOVE_ALL_PED_AMMO(p);
        TASK::TASK_COMBAT_PED(p, me, 0, 16, 0, 0);
    }
}

void SandboxAndBuilds::updateFirstPersonAndGhost(Ped me, float dt, bool menuOpen) {
    if (st_.firstPerson) {
        Vector3 head = game::coords(me);
        head.z += game::currentVehicle().valid() ? 0.52f : 0.65f;
        Vector3 rot = CAM::GET_GAMEPLAY_CAM_ROT(2);
        Vector3 dir = game::rotToDir(rot);
        Vector3 eye = game::vec(head.x + dir.x * 0.22f, head.y + dir.y * 0.22f, head.z);
        if (fpCam_ == -1) {
            fpCam_ = CAM::CREATE_CAMERA_WITH_PARAMS(0x5B289B21u, eye, rot, st_.firstPersonFov, TRUE, 2);
            if (fpCam_ != -1 && fpCam_ != 0) {
                CAM::SET_CAM_ACTIVE(fpCam_, TRUE);
                CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
            }
        }
        if (fpCam_ != -1 && fpCam_ != 0) {
            CAM::SET_CAM_COORD(fpCam_, eye, FALSE);
            CAM::SET_CAM_ROT(fpCam_, rot, 2, FALSE);
            CAM::SET_CAM_FOV(fpCam_, st_.firstPersonFov);
        }
    } else if (st_.ghostObserver && fpCam_ != -1) {
        if (!menuOpen && !ui_.isTypingSearch()) {
            if (GetAsyncKeyState(VK_LEFT) & 0x8000) ghostYaw_ += 1.6f * dt;
            if (GetAsyncKeyState(VK_RIGHT) & 0x8000) ghostYaw_ -= 1.6f * dt;
            if (GetAsyncKeyState(VK_UP) & 0x8000) ghostPitch_ = std::clamp(ghostPitch_ + 1.2f * dt, -1.4f, 1.4f);
            if (GetAsyncKeyState(VK_DOWN) & 0x8000) ghostPitch_ = std::clamp(ghostPitch_ - 1.2f * dt, -1.4f, 1.4f);
            Vector3 fwd = game::vec(-std::sin(ghostYaw_) * std::cos(ghostPitch_),
                                    std::cos(ghostYaw_) * std::cos(ghostPitch_),
                                    std::sin(ghostPitch_));
            Vector3 rgt = game::vec(std::cos(ghostYaw_), std::sin(ghostYaw_), 0.0f);
            float sp = 16.0f * ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 3.5f : 1.0f);
            if (GetAsyncKeyState('W') & 0x8000) { ghostPos_.x += fwd.x * sp * dt; ghostPos_.y += fwd.y * sp * dt; ghostPos_.z += fwd.z * sp * dt; }
            if (GetAsyncKeyState('S') & 0x8000) { ghostPos_.x -= fwd.x * sp * dt; ghostPos_.y -= fwd.y * sp * dt; ghostPos_.z -= fwd.z * sp * dt; }
            if (GetAsyncKeyState('D') & 0x8000) { ghostPos_.x += rgt.x * sp * dt; ghostPos_.y += rgt.y * sp * dt; }
            if (GetAsyncKeyState('A') & 0x8000) { ghostPos_.x -= rgt.x * sp * dt; ghostPos_.y -= rgt.y * sp * dt; }
            if (GetAsyncKeyState(VK_SPACE) & 0x8000) ghostPos_.z += sp * dt;
            if (GetAsyncKeyState(VK_CONTROL) & 0x8000) ghostPos_.z -= sp * dt;
        }
        CAM::SET_CAM_COORD(fpCam_, ghostPos_, FALSE);
        CAM::SET_CAM_ROT(fpCam_, game::vec(toGameRot(ghostPitch_ * 57.2957795f), 0.0f, toGameRot(ghostYaw_ * 57.2957795f)), 2, FALSE);
    }
}

void SandboxAndBuilds::tick(float dt, double now, bool menuOpen) {
    Ped me = game::me();
    if (!game::exists(me)) return;
    updateWeatherFix(now);
    updateTornado(me, now, dt);
    updateBlackHole(me, now, dt);
    updateTelekinesis(me, menuOpen);
    updateGunModes(me, now);
    updateSuperPunch(me, now);
    updateIgnitionAndChain(me, now);
    updateGroundSlam(me);
    updateZombieMode(me, now);
    updateFirstPersonAndGhost(me, dt, menuOpen);
}

void SandboxAndBuilds::render(bool cleanMode) {
    if (cleanMode) return;
    if (st_.tornado && tornadoInit_) {
        float sx = 0, sy = 0;
        if (game::worldToScreen(game::vec(tornadoPos_.x, tornadoPos_.y, tornadoPos_.z + 6.0f), &sx, &sy) &&
            sx >= 0 && sx <= 1 && sy >= 0 && sy <= 1) {
            drawTextFont("TORNADO", sx, sy, 0.013f, cfg_.theme().accent2, 1, 2);
        }
    }
    if (st_.telekinesis && tkHolding_ && game::exists(tkEnt_)) {
        drawTextFont("TELEKINESIS [Release E to Launch]", 0.5f, 0.072f, 0.012f, cfg_.theme().accent, 1, 2);
    }
    if (st_.ghostObserver) {
        drawTextFont("GHOST OBSERVER", 0.5f, 0.032f, 0.013f, cfg_.theme().warn, 1, 2);
    }
}

}  // namespace vf
