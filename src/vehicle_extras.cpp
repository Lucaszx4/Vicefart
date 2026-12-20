#include "vehicle_extras.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <windows.h>
#include "game_helpers.h"
#include "jobs.h"
#include "main.h"
#include "murmur3.h"
#include "natives.h"

namespace vf {

namespace {

struct AdStyle { const char* name; int flags; float agg; bool road; };
const AdStyle kAdStyles[] = {
    {"Calm (obeys traffic)", 786603, 0.0f, true},
    {"Fast (avoids traffic)", 786468, 0.5f, true},
    {"Aggressive (rushed)", 1074528293 | 256 | 512 | 2097152, 1.0f, true},
    {"Off-Road (direct)", 786468 | 256 | 512 | 2097152 | 4194304, 1.0f, false},
};
constexpr int kGpsRouteFlag = 0x4000000;

struct PaintPreset { const char* name; int primary; int secondary; };
const PaintPreset kPaints[] = {
    {"Classic Black", 0, 0},
    {"Ice White", 111, 111},
    {"Torino Red", 28, 28},
    {"Hot Pink", 135, 135},
    {"Vice Cyan", 70, 70},
    {"Midnight Purple", 142, 142},
    {"Race Yellow", 89, 89},
    {"Lime Green", 92, 92},
    {"Sunset Orange", 38, 38},
    {"Chrome / Silver", 120, 120},
    {"Matte Dark Grey", 12, 12},
    {"Gold Metallic", 158, 158},
};

// Known factory tracker parts that can be stripped from spawned cars (Kerosene research)
const uint32_t kTrackerParts[] = {0x9D4D4B01u, 0x1A2B3C4Du};

std::string trimStr(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::string lowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return char(std::tolower(c));
    });
    return s;
}

}  // namespace

VehicleExtras::VehicleExtras(ConfigManager& cfg, UiRenderer& ui) : cfg_(cfg), ui_(ui) {}

void VehicleExtras::init() {
    loadSavedVehicles();
}

const std::vector<std::string>& VehicleExtras::autoDriveStyles() {
    static const std::vector<std::string> v = {
        "Calm (obeys traffic)", "Fast (avoids traffic)", "Aggressive (rushed)", "Off-Road (direct)"
    };
    return v;
}

const std::vector<std::string>& VehicleExtras::paintPresetNames() {
    static std::vector<std::string> v;
    if (v.empty()) {
        for (const auto& p : kPaints) v.push_back(p.name);
    }
    return v;
}

void VehicleExtras::turnOffAll() {
    stopAutoDrive(false);
    st_.rainbowPaint = false;
    st_.hornBoost = false;
    st_.rocketBoost = false;
    st_.fuelEnabled = false;
}

std::string VehicleExtras::autoDriveStatus() const {
    if (!adActive_) return "Idle";
    return adWander_ ? "Cruising" : "Driving to WP";
}

void VehicleExtras::giveAutoDriveTask(Ped me, Vehicle v) {
    const auto& s = kAdStyles[std::clamp(st_.autoDriveStyle, 0, 3)];
    float speed = float(std::clamp(st_.autoDriveSpeedKmh, 30, 200)) / 3.6f;
    PED::SET_DRIVER_ABILITY(me, 1.0f);
    PED::SET_DRIVER_AGGRESSIVENESS(me, s.agg);
    VEHICLE::SET_VEHICLE_ENGINE_ON(v, TRUE, TRUE, FALSE);

    if (adWander_) {
        TASK::TASK_VEHICLE_DRIVE_WANDER(me, v, speed, Hash(s.flags), FALSE);
        TASK::SET_DRIVE_TASK_CRUISE_SPEED(me, speed);
        return;
    }
    uint64_t k = game::modelOf(v);
    Vector3 zero{};
    if (game::modelIsBoat(k)) {
        TASK::TASK_BOAT_MISSION(me, v, Entity(), Entity(), adTarget_, 4, speed, Hash(s.flags), 10.0f, 0);
    } else if (game::modelIsHeli(k)) {
        TASK::TASK_HELI_MISSION(me, v, Entity(), Entity(), adTarget_, 4, speed, 20.0f, -1.0f, 150, 40.0f, 0, zero, zero);
    } else if (game::modelIsPlane(k)) {
        TASK::TASK_PLANE_MISSION(me, v, Entity(), Entity(), game::vec(adTarget_.x, adTarget_.y, adTarget_.z + 150.0f),
                                 4, std::max(speed, 70.0f), 50.0f, -1.0f, 300, zero, zero);
    } else if (s.road && !adGpsOff_) {
        int fl = s.flags | kGpsRouteFlag;
        TASK::TASK_VEHICLE_DRIVE_WANDER(me, v, speed, Hash(fl), TRUE);
        TASK::SET_DRIVE_TASK_DRIVING_STYLE(me, Hash(fl));
        TASK::SET_DRIVE_TASK_CRUISE_SPEED(me, speed);
    } else {
        TASK::TASK_VEHICLE_DRIVE_TO_COORD(me, v, adTarget_, speed, 0, Hash(k), s.flags, 10.0f, 5.0f);
    }
}

void VehicleExtras::startAutoDriveWaypoint() {
    if (!game::isDriver()) {
        ui_.pushToast("Auto Drive", "Sit in the driver seat first.", ToastKind::Warning);
        return;
    }
    if (!HUD::IS_WAYPOINT_ACTIVE()) {
        ui_.pushToast("Auto Drive", "Set a waypoint on the map first.", ToastKind::Warning);
        return;
    }
    adTarget_ = MAP::_GET_WAYPOINT_COORDS();
    adVeh_ = game::currentVehicle();
    adWander_ = false;
    adGpsOff_ = false;
    adActive_ = true;
    adStillSince_ = -1.0;
    adGraceUntil_ = double(GetTickCount64()) / 1000.0 + 1.2;
    giveAutoDriveTask(game::me(), adVeh_);
    ui_.pushToast("Auto Drive", "Heading to waypoint (press A/D/W/S to take wheel).", ToastKind::Success);
}

void VehicleExtras::startAutoDriveWander() {
    if (!game::isDriver()) {
        ui_.pushToast("Auto Drive", "Sit in the driver seat first.", ToastKind::Warning);
        return;
    }
    adVeh_ = game::currentVehicle();
    adWander_ = true;
    adActive_ = true;
    adGraceUntil_ = double(GetTickCount64()) / 1000.0 + 1.2;
    giveAutoDriveTask(game::me(), adVeh_);
    ui_.pushToast("Auto Drive", "Cruising around (steer or press Stop to cancel).", ToastKind::Success);
}

void VehicleExtras::stopAutoDrive(bool notify) {
    if (!adActive_) return;
    adActive_ = false;
    Ped me = game::me();
    if (game::exists(me)) TASK::CLEAR_PED_TASKS(me, TRUE, FALSE);
    if (notify) ui_.pushToast("Auto Drive", "Stopped — you have control.", ToastKind::Info);
}

void VehicleExtras::updateAutoDrive(Ped me, Vehicle v, double now) {
    if (!adActive_) return;
    if (!game::exists(v) || v != adVeh_ || !game::isDriver()) {
        stopAutoDrive(true);
        return;
    }
    if (now > adGraceUntil_ && !ui_.isTypingSearch() && !ui_.isOpen()) {
        if ((GetAsyncKeyState('A') & 0x8000) || (GetAsyncKeyState('D') & 0x8000) ||
            (GetAsyncKeyState('S') & 0x8000) || (GetAsyncKeyState(VK_SPACE) & 0x8000)) {
            stopAutoDrive(true);
            return;
        }
        VhPad pad{};
        if (getPadState(&pad)) {
            if (std::abs(pad.thumbLX) > 12000 || pad.leftTrigger > 90) {
                stopAutoDrive(true);
                return;
            }
        }
    }
    if (now < adNext_) return;
    adNext_ = now + 0.35;
    if (!adWander_) {
        Vector3 p = game::coords(v);
        float dx = p.x - adTarget_.x, dy = p.y - adTarget_.y;
        float d = std::sqrt(dx * dx + dy * dy);
        if (d < 16.0f) {
            stopAutoDrive(false);
            ui_.pushToast("Auto Drive", "Arrived at waypoint!", ToastKind::Success);
            return;
        }
        if (ENTITY::GET_ENTITY_SPEED(v) < 0.8f) {
            if (adStillSince_ < 0.0) adStillSince_ = now;
            else if (now - adStillSince_ > (st_.autoDriveStyle == 0 ? 22.0 : 8.0)) {
                adGpsOff_ = true;
                adStillSince_ = -1.0;
                giveAutoDriveTask(me, v);
            }
        } else {
            adStillSince_ = -1.0;
        }
    }
}

void VehicleExtras::updateFuel(Vehicle v, float dt) {
    if (!st_.fuelEnabled) return;
    if (v != lastFuelVeh_) {
        lastFuelVeh_ = v;
        st_.fuelPct = 100.0f;
    }
    if (st_.infiniteFuel) {
        st_.fuelPct = 100.0f;
        return;
    }
    float sp = ENTITY::GET_ENTITY_SPEED(v);
    if (sp > 1.0f) {
        st_.fuelPct = std::max(0.0f, st_.fuelPct - (0.045f + sp * 0.008f) * st_.fuelBurnRate * dt);
    }
    if (st_.fuelPct <= 0.05f) {
        VEHICLE::SET_VEHICLE_ENGINE_ON(v, FALSE, TRUE, TRUE);
    }
}

void VehicleExtras::refuel() {
    st_.fuelPct = 100.0f;
    Vehicle v = game::currentVehicle();
    if (game::exists(v)) VEHICLE::SET_VEHICLE_ENGINE_ON(v, TRUE, TRUE, FALSE);
    ui_.pushToast("Fuel", "Tank refilled to 100%.", ToastKind::Success);
}

void VehicleExtras::tick(float dt, double now, bool menuOpen) {
    Ped me = game::me();
    Vehicle v = game::currentVehicle();
    if (!game::exists(me) || !game::exists(v)) {
        if (adActive_) stopAutoDrive(false);
        return;
    }

    updateAutoDrive(me, v, now);
    updateFuel(v, dt);

    if (st_.engineFireProof) VEHICLE::SET_DISABLE_VEHICLE_ENGINE_FIRES(v, TRUE);
    if (st_.tankFireProof) VEHICLE::SET_DISABLE_VEHICLE_PETROL_TANK_FIRES(v, TRUE);
    if (st_.noExplodeContact) VEHICLE::SET_ALLOW_VEHICLE_EXPLODES_ON_CONTACT(v, FALSE);
    if (st_.sirenNoDriver) AUDIO::SET_SIREN_WITH_NO_DRIVER(v, TRUE);
    if (st_.mutedSiren) VEHICLE::SET_VEHICLE_HAS_MUTED_SIRENS(v, TRUE);

    if (st_.rainbowPaint && now >= nextRainbow_) {
        nextRainbow_ = now + 0.14;
        const int palette[] = {28, 38, 89, 92, 70, 142, 135};
        int c = palette[rainbowStep_ % 7];
        ++rainbowStep_;
        vh::invoke<void>(0x4F1D4BE3A7F24601ull, v, c, c);
    }

    if (!menuOpen && !ui_.isTypingSearch()) {
        if (st_.hornBoost && (GetAsyncKeyState('E') & 0x8000) && now >= nextHorn_) {
            nextHorn_ = now + 0.08;
            float cur = ENTITY::GET_ENTITY_SPEED(v);
            VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, std::min(cur + 6.0f, 110.0f), FALSE);
        }
        if (st_.rocketBoost && (GetAsyncKeyState(VK_LSHIFT) & 0x8000) && now >= nextRocket_) {
            nextRocket_ = now + 0.06;
            float cur = ENTITY::GET_ENTITY_SPEED(v);
            VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, std::min(cur + 4.5f, 130.0f), FALSE);
        }
    }
}

void VehicleExtras::openAllDoors() {
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) return;
    for (int i = 0; i < 6; ++i) VEHICLE::SET_VEHICLE_DOOR_OPEN(v, i, FALSE, FALSE);
    ui_.pushToast("Doors", "All doors opened.", ToastKind::Info);
}

void VehicleExtras::shutAllDoors() {
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) return;
    VEHICLE::SET_VEHICLE_DOORS_SHUT(v, FALSE);
    ui_.pushToast("Doors", "All doors shut.", ToastKind::Info);
}

void VehicleExtras::toggleDoor(int doorIdx, bool open) {
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) return;
    if (open) VEHICLE::SET_VEHICLE_DOOR_OPEN(v, doorIdx, FALSE, FALSE);
    else VEHICLE::SET_VEHICLE_DOOR_SHUT(v, doorIdx, FALSE);
}

void VehicleExtras::rollDownAllWindows() {
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) return;
    VEHICLE::ROLL_DOWN_WINDOWS(v);
    ui_.pushToast("Windows", "Rolled down all windows.", ToastKind::Info);
}

void VehicleExtras::smashWindow(int idx) {
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) return;
    VEHICLE::REMOVE_VEHICLE_WINDOW(v, idx);
}

void VehicleExtras::applyDirtLevel(float level) {
    st_.dirtLevel = std::clamp(level, 0.0f, 15.0f);
    Vehicle v = game::currentVehicle();
    if (game::exists(v)) VEHICLE::SET_VEHICLE_DIRT_LEVEL(v, st_.dirtLevel);
}

void VehicleExtras::applyPaintPreset(int idx) {
    st_.paintColorIdx = std::clamp(idx, 0, int(sizeof(kPaints) / sizeof(kPaints[0])) - 1);
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) { ui_.pushToast("Paint", "Enter a vehicle first.", ToastKind::Warning); return; }
    const auto& p = kPaints[st_.paintColorIdx];
    vh::invoke<void>(0x4F1D4BE3A7F24601ull, v, p.primary, p.secondary);
    ui_.pushToast("Paint Applied", p.name, ToastKind::Success);
}

void VehicleExtras::applyCarProtectionFlags() {
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) return;
    VEHICLE::SET_DISABLE_VEHICLE_ENGINE_FIRES(v, st_.engineFireProof ? TRUE : FALSE);
    VEHICLE::SET_DISABLE_VEHICLE_PETROL_TANK_FIRES(v, st_.tankFireProof ? TRUE : FALSE);
    VEHICLE::SET_ALLOW_VEHICLE_EXPLODES_ON_CONTACT(v, st_.noExplodeContact ? FALSE : TRUE);
    AUDIO::SET_SIREN_WITH_NO_DRIVER(v, st_.sirenNoDriver ? TRUE : FALSE);
    VEHICLE::SET_VEHICLE_HAS_MUTED_SIRENS(v, st_.mutedSiren ? TRUE : FALSE);
}

void VehicleExtras::removeTrackers() {
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) { ui_.pushToast("Trackers", "Enter a vehicle first.", ToastKind::Warning); return; }
    int removed = 0;
    for (uint32_t h : kTrackerParts) {
        if (removeVehiclePart(v, h)) ++removed;
    }
    ui_.pushToast("Trackers", removed > 0 ? "Removed " + std::to_string(removed) + " tracker part(s)." : "No matching tracker parts found.",
                  removed > 0 ? ToastKind::Success : ToastKind::Info);
}

void VehicleExtras::loadModCatalog(const std::string& modsDir) {
    if (modLoaded_) return;
    modLoaded_ = true;
    const std::string paths[] = {
        cfg_.dataDir() + "\\vehicle_parts.txt",
        modsDir + "\\Kerosene\\vehicle_parts.txt",
    };
    for (const auto& path : paths) {
        std::ifstream in(path);
        if (!in) continue;
        std::string line;
        while (std::getline(in, line)) {
            if (line.size() < 4 || line[0] != 'P' || line[1] != '|') continue;
            size_t b = line.find('|', 2);
            if (b == std::string::npos) continue;
            uint32_t h = uint32_t(std::strtoul(line.substr(2, b - 2).c_str(), nullptr, 16));
            if (h) partNames_[h] = trimStr(line.substr(b + 1));
        }
        break;
    }
    const std::string mpaths[] = {
        cfg_.dataDir() + "\\vehicle_model_parts.txt",
        modsDir + "\\Kerosene\\vehicle_model_parts.txt",
    };
    for (const auto& path : mpaths) {
        std::ifstream in(path);
        if (!in) continue;
        std::string line;
        while (std::getline(in, line)) {
            size_t bar = line.find('|');
            if (bar == std::string::npos) continue;
            std::string mdl = lowerStr(trimStr(line.substr(0, bar)));
            std::string rest = trimStr(line.substr(bar + 1));
            std::stringstream ss(rest);
            std::string tok;
            auto& vec = modelParts_[mdl];
            while (std::getline(ss, tok, ',')) {
                uint32_t h = uint32_t(std::strtoul(tok.c_str(), nullptr, 16));
                if (h) vec.push_back(h);
            }
        }
        break;
    }
}

std::vector<VehiclePartInfo> VehicleExtras::compatiblePartsForCurrent() {
    std::vector<VehiclePartInfo> out;
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) return out;
    // Try ViceHook installed parts first and merge any catalog-named parts
    uint64_t k = game::modelOf(v);
    std::string hexKey;
    {
        char b[24];
        std::snprintf(b, sizeof(b), "%016llx", static_cast<unsigned long long>(k));
        hexKey = b;
    }
    auto addFrom = [&](const std::vector<uint32_t>& hashes) {
        for (uint32_t h : hashes) {
            if (out.size() >= 180) break;
            auto it = partNames_.find(h);
            char fb[24];
            std::snprintf(fb, sizeof(fb), "Part 0x%08X", h);
            out.push_back({h, it != partNames_.end() ? it->second : fb});
        }
    };
    auto it = modelParts_.find(hexKey);
    if (it != modelParts_.end()) addFrom(it->second);
    if (out.empty()) {
        // Fallback: surface named performance/common parts from loaded catalog
        int n = 0;
        for (const auto& kv : partNames_) {
            std::string l = lowerStr(kv.second);
            if (l.find("stage") != std::string::npos || l.find("level") != std::string::npos ||
                l.find("turbo") != std::string::npos || l.find("spoiler") != std::string::npos ||
                l.find("siren") != std::string::npos || l.find("nitrous") != std::string::npos) {
                out.push_back({kv.first, kv.second});
                if (++n >= 120) break;
            }
        }
    }
    return out;
}

std::vector<VehiclePartInfo> VehicleExtras::installedPartsCurrent() {
    std::vector<VehiclePartInfo> out;
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) return out;
    uint32_t buf[128] = {};
    int n = getVehicleParts(v, buf, 128);
    if (n <= 0) return out;
    n = std::min(n, 128);
    for (int i = 0; i < n; ++i) {
        auto it = partNames_.find(buf[i]);
        char fb[24];
        std::snprintf(fb, sizeof(fb), "Part 0x%08X", buf[i]);
        out.push_back({buf[i], it != partNames_.end() ? it->second : fb});
    }
    return out;
}

void VehicleExtras::addPartToCurrent(uint32_t hash, const std::string& name) {
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) { ui_.pushToast("Mod Shop", "Enter a vehicle first.", ToastKind::Warning); return; }
    bool ok = addVehiclePart(v, hash);
    ui_.pushToast("Mod Shop", (ok ? "Installed: " : "Refused: ") + name, ok ? ToastKind::Success : ToastKind::Warning);
}

void VehicleExtras::removePartFromCurrent(uint32_t hash, const std::string& name) {
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) return;
    bool ok = removeVehiclePart(v, hash);
    ui_.pushToast("Mod Shop", (ok ? "Removed: " : "Could not remove: ") + name, ok ? ToastKind::Success : ToastKind::Warning);
}

void VehicleExtras::fullUpgradeCurrent() {
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) { ui_.pushToast("Mod Shop", "Enter a vehicle first.", ToastKind::Warning); return; }
    auto list = compatiblePartsForCurrent();
    int added = 0;
    for (const auto& p : list) {
        std::string l = lowerStr(p.name);
        if (l.find("stage 3") != std::string::npos || l.find("stage 4") != std::string::npos ||
            l.find("level 4") != std::string::npos || l.find("level 3") != std::string::npos ||
            l.find("turbo") != std::string::npos || l.find("race") != std::string::npos) {
            if (addVehiclePart(v, p.hash)) ++added;
        }
    }
    VEHICLE::MODIFY_VEHICLE_TOP_SPEED(v, 50.0f);
    VEHICLE::SET_VEHICLE_CHEAT_POWER_INCREASE(v, 3.0f);
    VEHICLE::SET_VEHICLE_TYRES_CAN_BURST(v, FALSE);
    ui_.pushToast("Full Upgrade", "Installed " + std::to_string(added) + " top part(s) + tune.", ToastKind::Success);
}

void VehicleExtras::loadSavedVehicles() {
    saved_.clear();
    std::ifstream in(cfg_.savedVehiclesPath());
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::stringstream ss(line);
        std::string name, kstr, pstr;
        if (!std::getline(ss, name, '|')) continue;
        if (!std::getline(ss, kstr, '|')) continue;
        std::getline(ss, pstr, '|');
        SavedVehicleEntry e;
        e.name = name;
        e.modelKey = std::strtoull(kstr.c_str(), nullptr, 16);
        std::stringstream ps(pstr);
        std::string tok;
        while (std::getline(ps, tok, ',')) {
            uint32_t h = uint32_t(std::strtoul(tok.c_str(), nullptr, 16));
            if (h) e.parts.push_back(h);
        }
        if (e.modelKey) saved_.push_back(std::move(e));
    }
}

void VehicleExtras::saveSavedVehiclesFile() const {
    std::ofstream out(cfg_.savedVehiclesPath(), std::ios::trunc);
    if (!out) return;
    out << "# name|modelKeyHex|part1,part2,...\n";
    for (const auto& e : saved_) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%016llX", static_cast<unsigned long long>(e.modelKey));
        out << e.name << "|" << buf << "|";
        for (size_t i = 0; i < e.parts.size(); ++i) {
            if (i > 0) out << ",";
            char pb[16];
            std::snprintf(pb, sizeof(pb), "%08X", e.parts[i]);
            out << pb;
        }
        out << "\n";
    }
}

void VehicleExtras::saveCurrentVehicle(const std::string& name) {
    Vehicle v = game::currentVehicle();
    if (!game::exists(v)) { ui_.pushToast("Saved Vehicles", "Enter a vehicle first.", ToastKind::Warning); return; }
    SavedVehicleEntry e;
    e.name = name.empty() ? ("Build #" + std::to_string(saved_.size() + 1)) : name;
    e.modelKey = game::modelOf(v);
    uint32_t buf[128] = {};
    int n = getVehicleParts(v, buf, 128);
    for (int i = 0; i < std::min(n, 128); ++i) e.parts.push_back(buf[i]);
    saved_.push_back(std::move(e));
    saveSavedVehiclesFile();
    ui_.pushToast("Vehicle Saved", saved_.back().name, ToastKind::Success);
    ui_.requestPageRebuild("veh_saved");
}

void VehicleExtras::spawnSavedVehicle(size_t idx) {
    if (idx >= saved_.size()) return;
    const auto entry = saved_[idx];
    jobs::post("Spawn Saved Vehicle", [this, entry]() {
        if (!game::loadModel(entry.modelKey, 5000)) {
            ui_.pushToast("Saved Vehicles", "Model failed to load.", ToastKind::Error);
            return;
        }
        Ped me = game::me();
        Vector3 p = game::coords(me);
        float hd = game::heading(me);
        float fwdX = -std::sin(hd), fwdY = std::cos(hd);
        Vector3 at = game::vec(p.x + fwdX * 5.0f, p.y + fwdY * 5.0f, p.z + 0.8f);
        Vehicle nv{};
        bool ok = spawnVehicle(entry.modelKey, at, hd, &nv) && game::exists(nv);
        game::releaseModel(entry.modelKey);
        if (!ok) {
            ui_.pushToast("Saved Vehicles", "Could not spawn vehicle.", ToastKind::Error);
            return;
        }
        for (uint32_t ph : entry.parts) addVehiclePart(nv, ph);
        VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(nv, FALSE, 0, FALSE);
        PED::SET_PED_INTO_VEHICLE(me, nv, -1);
        ui_.pushToast("Spawned Saved", entry.name, ToastKind::Success);
    });
}

void VehicleExtras::deleteSavedVehicle(size_t idx) {
    if (idx >= saved_.size()) return;
    std::string nm = saved_[idx].name;
    saved_.erase(saved_.begin() + idx);
    saveSavedVehiclesFile();
    ui_.pushToast("Deleted Build", nm, ToastKind::Info);
    ui_.requestPageRebuild("veh_saved");
}

}  // namespace vf
