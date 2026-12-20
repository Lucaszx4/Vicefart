#include "visuals.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "game_helpers.h"
#include "main.h"
#include "natives.h"

namespace vf {

namespace {

constexpr uint32_t kColors[] = {
    0x00000000u, 0xFFFFFFFFu, 0xFF4848FFu, 0xFF9A2EFFu, 0xFFE14AFFu,
    0x4CE06AFFu, 0x3EE0F0FFu, 0x4A90FFFFu, 0xA66BFFFFu, 0xFF6BC8FFu, 0xA0A0A8FFu
};
constexpr float kRadarRanges[] = {50.0f, 100.0f, 200.0f, 400.0f};
constexpr float kRadarSizes[] = {0.15f, 0.20f, 0.26f};
constexpr float kUnitPerMps[] = {2.2369363f, 3.6f, 1.0f};
constexpr const char* kUnitLbl[] = {"MPH", "KM/H", "M/S"};

uint32_t resolveColor(int idx, const Theme& t, float op) {
    idx = std::clamp(idx, 0, int(sizeof(kColors) / sizeof(kColors[0])) - 1);
    uint32_t c = (idx == 0) ? t.accent2 : kColors[idx];
    return ColorUtil::withAlpha(c, op);
}

bool onScreen(float sx, float sy) {
    return sx >= -0.05f && sx <= 1.05f && sy >= -0.05f && sy <= 1.05f;
}

Vector3 aimPointOf(const Ped& p, bool chest) {
    Vector3 bp{};
    if (game::pedBonePos(p, chest, &bp)) return bp;
    Vector3 pos = game::coords(p);
    pos.z += chest ? 0.22f : 0.62f;
    return pos;
}

}  // namespace

Visuals::Visuals(ConfigManager& cfg, UiRenderer& ui) : cfg_(cfg), ui_(ui) {}

const std::vector<std::string>& Visuals::boxNames() {
    static const std::vector<std::string> v = {"Off", "Full Box", "Corners"};
    return v;
}
const std::vector<std::string>& Visuals::chStyleNames() {
    static const std::vector<std::string> v = {"Dot", "Cross", "Cross + Dot", "T-Shape", "Square"};
    return v;
}
const std::vector<std::string>& Visuals::colorNames() {
    static const std::vector<std::string> v = {
        "Theme Accent", "White", "Red", "Orange", "Yellow",
        "Green", "Cyan", "Blue", "Purple", "Pink", "Grey"
    };
    return v;
}
const std::vector<std::string>& Visuals::radarCornerNames() {
    static const std::vector<std::string> v = {"Top Left", "Top Right", "Bottom Left", "Bottom Right"};
    return v;
}
const std::vector<std::string>& Visuals::radarRangeNames() {
    static const std::vector<std::string> v = {"50 m", "100 m", "200 m", "400 m"};
    return v;
}
const std::vector<std::string>& Visuals::radarSizeNames() {
    static const std::vector<std::string> v = {"Small", "Medium", "Large"};
    return v;
}
const std::vector<std::string>& Visuals::speedoUnitNames() {
    static const std::vector<std::string> v = {"MPH", "KM/H", "M/S"};
    return v;
}
const std::vector<std::string>& Visuals::speedoPlaceNames() {
    static const std::vector<std::string> v = {"Bottom Right", "Bottom Centre", "Top Right"};
    return v;
}
const std::vector<std::string>& Visuals::aimModeNames() {
    static const std::vector<std::string> v = {"Off", "Silent Aim (Bullet)", "Silent Aim (Direct Hit)"};
    return v;
}
const std::vector<std::string>& Visuals::aimPartNames() {
    static const std::vector<std::string> v = {"Head", "Chest"};
    return v;
}
const std::vector<std::string>& Visuals::aimFilterNames() {
    static const std::vector<std::string> v = {"Hostile Only", "All Living Peds"};
    return v;
}
std::string Visuals::aimLockedSummary() const {
    if (!aimLock_.ped.valid()) return "None";
    char b[48];
    std::snprintf(b, sizeof(b), "%.0f m locked", aimLock_.distance);
    return b;
}

void Visuals::turnOffAll() {
    st_.pedEsp = false;
    st_.vehEsp = false;
    st_.waypointMarker = false;
    st_.crosshair = false;
    st_.radar = false;
    st_.speedo = false;
    st_.aimAssist = false;
    peds_.clear();
    vehs_.clear();
    aimCands_.clear();
    aimInFlight_.clear();
    aimLock_ = {};
    aimArmed_ = false;
    aimWeapon_ = 0;
    lockedPed_ = Ped{};
}

void Visuals::tick(float dt, double now) {
    Ped self = game::me();
    if (!game::exists(self)) {
        readyAt_ = -1.0;
        peds_.clear();
        vehs_.clear();
        aimCands_.clear();
        aimInFlight_.clear();
        aimLock_ = {};
        aimArmed_ = false;
        lockedPed_ = Ped{};
        return;
    }
    if (readyAt_ < 0.0) readyAt_ = now + 1.5;
    if (now < readyAt_) return;

    updateSpeedo(dt);
    if (st_.pedEsp || st_.vehEsp || st_.radar) {
        if (now >= nextScan_) {
            nextScan_ = now + 0.35;
            updateScan(now);
        }
        // Refresh coordinates, distance, and health EVERY frame (eliminates 4.5 Hz laggy ESP/radar!)
        refreshTrackedEntities();
    } else {
        peds_.clear();
        vehs_.clear();
    }
    if (st_.aimAssist && st_.aimMode != 0) {
        updateAimAssist(now);
    } else {
        aimCands_.clear();
        aimInFlight_.clear();
        aimLock_ = {};
        aimArmed_ = false;
        lockedPed_ = Ped{};
    }
}

void Visuals::updateScan(double /*now*/) {
    Ped self = game::me();
    Vector3 mePos = game::coords(self);
    float maxP = float(std::max(st_.pedMaxDist, st_.radar ? int(kRadarRanges[std::clamp(st_.radarRange, 0, 3)]) : 0));
    float maxV = float(std::max(st_.vehMaxDist, st_.radar ? int(kRadarRanges[std::clamp(st_.radarRange, 0, 3)]) : 0));

    peds_.clear();
    if (st_.pedEsp || (st_.radar && st_.radarPeds)) {
        auto raw = game::nearbyPeds(maxP, std::max(st_.pedMaxCount * 2, 48));
        if (raw.size() >= 12) {
            for (size_t i = raw.size() - 4; i < raw.size() && int(raw.size()) < 64; ++i) {
                for (const Ped& extra : game::pedsNear(raw[i], 12)) {
                    bool dup = false;
                    for (const Ped& e : raw) if (e == extra) { dup = true; break; }
                    if (!dup && game::dist(game::coords(extra), mePos) <= maxP) raw.push_back(extra);
                }
            }
        }
        for (const Ped& p : raw) {
            if (!game::exists(p)) continue;
            bool dead = PED::IS_PED_DEAD_OR_DYING(p, TRUE) != FALSE;
            if (dead && !st_.pedShowDead) continue;
            bool hostile = PED::IS_PED_IN_COMBAT(p, self) != FALSE;
            if (st_.pedHostileOnly && !hostile) continue;
            Vector3 c = game::coords(p);
            int hp = ENTITY::GET_ENTITY_HEALTH(p);
            int mhp = std::max(1, ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE));
            peds_.push_back({p, c, game::dist(c, mePos), hp, mhp, dead, hostile});
        }
    }

    vehs_.clear();
    if (st_.vehEsp || (st_.radar && st_.radarVehicles)) {
        auto raw = game::nearbyVehicles(maxV, std::max(st_.vehMaxCount * 2, 24));
        for (const Vehicle& v : raw) {
            if (!game::exists(v)) continue;
            Vector3 c = game::coords(v);
            vehs_.push_back({v, c, game::dist(c, mePos), VEHICLE::GET_VEHICLE_ENGINE_HEALTH(v)});
        }
    }
}

void Visuals::refreshTrackedEntities() {
    Ped self = game::me();
    if (!game::exists(self)) return;
    Vector3 mePos = game::coords(self);

    for (size_t i = 0; i < peds_.size();) {
        auto& cp = peds_[i];
        if (!game::exists(cp.ent)) {
            peds_.erase(peds_.begin() + ptrdiff_t(i));
            continue;
        }
        cp.pos = game::coords(cp.ent);
        cp.dist = game::dist(cp.pos, mePos);
        cp.dead = PED::IS_PED_DEAD_OR_DYING(cp.ent, TRUE) != FALSE;
        cp.hp = ENTITY::GET_ENTITY_HEALTH(cp.ent);
        ++i;
    }

    for (size_t i = 0; i < vehs_.size();) {
        auto& cv = vehs_[i];
        if (!game::exists(cv.ent)) {
            vehs_.erase(vehs_.begin() + ptrdiff_t(i));
            continue;
        }
        cv.pos = game::coords(cv.ent);
        cv.dist = game::dist(cv.pos, mePos);
        cv.engineHp = VEHICLE::GET_VEHICLE_ENGINE_HEALTH(cv.ent);
        ++i;
    }
}

void Visuals::updateSpeedo(float dt) {
    Vehicle v = game::currentVehicle();
    if (!st_.speedo || !game::exists(v)) {
        speedoInVeh_ = false;
        speedoVeh_ = Vehicle{};
        return;
    }
    if (v != speedoVeh_) {
        speedoVeh_ = v;
        speedoShown_ = 0.0f;
        speedoPeak_ = 0.0f;
    }
    speedoInVeh_ = true;
    float s = ENTITY::GET_ENTITY_SPEED(v);
    if (!std::isfinite(s) || s < 0.0f || s > 400.0f) s = 0.0f;
    float k = 1.0f - std::exp(-8.5f * std::clamp(dt, 0.001f, 0.1f));
    speedoShown_ += (s - speedoShown_) * k;
    if (speedoShown_ > speedoPeak_) speedoPeak_ = speedoShown_;
}

void Visuals::scanAimCandidates(double /*now*/) {
    Ped self = game::me();
    aimWeapon_ = game::heldWeapon(self);
    aimArmed_ = game::isWeaponGun(aimWeapon_);
    std::vector<AimCandidate> prev;
    prev.swap(aimCands_);
    if (!aimArmed_) return;

    Vector3 origin = game::coords(self);
    float reach = float(st_.aimMaxDist) + 15.0f;
    auto addCand = [&](const Ped& p, bool inReach) {
        if (int(aimCands_.size()) >= 64 || !p.valid() || p == self) return;
        for (const auto& c : aimCands_) if (c.ped == p) return;
        if (!inReach && (!game::exists(p) || game::dist(game::coords(p), origin) > reach)) return;
        if (ENTITY::IS_ENTITY_DEAD(p) || PED::IS_PED_DEAD_OR_DYING(p, TRUE)) return;
        if (!PED::IS_PED_HUMAN(p)) return;
        for (const auto& c : prev) {
            if (c.ped == p) { aimCands_.push_back(c); return; }
        }
        aimCands_.push_back({p, game::modelOf(p)});
    };

    auto around = game::nearbyPeds(float(st_.aimMaxDist), 64);
    for (const Ped& p : around) addCand(p, true);
    // Player's own nearby list is short (~16 peds); expand via the 4 farthest peds' lists.
    if (around.size() >= 12) {
        for (size_t i = around.size() - 4; i < around.size() && int(aimCands_.size()) < 64; ++i) {
            for (const Ped& p : game::pedsNear(around[i], 16)) addCand(p, false);
        }
    }
}

void Visuals::selectAimLock() {
    if (!aimArmed_ || aimCands_.empty()) {
        aimLock_ = {};
        lockedPed_ = Ped{};
        return;
    }
    Ped self = game::me();
    Vector3 origin = game::coords(self);
    Vector3 cam = CAM::GET_GAMEPLAY_CAM_COORD();
    float aspect = game::windowAspect();
    float maxRadius = float(std::clamp(st_.aimFovPct, 3, 35)) * 0.01f;
    bool targetChest = (st_.aimPart == 1 || st_.aimTargetChest);

    AimLock in[64];
    int n = 0;
    for (const auto& c : aimCands_) {
        if (!game::exists(c.ped)) continue;
        Vector3 originPos = game::coords(c.ped);
        float d = game::dist(originPos, origin);
        if (!(d <= float(st_.aimMaxDist))) continue;
        Vector3 pos = aimPointOf(c.ped, targetChest);
        float sx = 0.0f, sy = 0.0f;
        if (!game::worldToScreen(pos, &sx, &sy)) continue;
        float dx = (sx - 0.5f) * aspect, dy = sy - 0.5f;
        float r = std::sqrt(dx * dx + dy * dy);
        if (!(r <= maxRadius)) continue;
        in[n++] = {c.ped, c.model, pos, sx, sy, d, r};
    }

    std::sort(in, in + n, [&](const AimLock& a, const AimLock& b) {
        if (a.radius != b.radius) return a.radius < b.radius;
        return a.ped == aimLock_.ped && b.ped != aimLock_.ped;
    });

    Vehicle myVeh = game::currentVehicle();
    int probes = 0;
    for (int i = 0; i < n; ++i) {
        const AimLock& t = in[i];
        if (!game::exists(t.ped) || ENTITY::IS_ENTITY_DEAD(t.ped)) continue;
        if (myVeh.valid() && PED::IS_PED_IN_ANY_VEHICLE(t.ped, FALSE, FALSE, FALSE) &&
            PED::GET_VEHICLE_PED_IS_USING(t.ped, FALSE) == myVeh) continue;
        if (st_.aimFilter == 0 && !PED::IS_PED_IN_COMBAT(t.ped, self)) continue;
        if (st_.aimLos) {
            if (probes++ >= 3) break;
            Vector3 hitAt{};
            Entity hitEnt{};
            int pr = game::losProbe(cam, t.aim, myVeh.valid() ? Entity(myVeh) : Entity(self), &hitAt, &hitEnt);
            if (pr == 0) {
                if (!aimProbeWarned_) {
                    aimProbeWarned_ = true;
                    logLine("[Vicefart] Silent Aim: LOS probe returned unknown; wall check skipped.");
                }
            } else if (pr == 2) {
                bool okHit = (hitEnt == Entity(t.ped)) || (game::dist(hitAt, t.aim) <= 0.65f) ||
                             (hitEnt.valid() && PED::IS_PED_IN_ANY_VEHICLE(t.ped, FALSE, FALSE, FALSE) &&
                              PED::GET_VEHICLE_PED_IS_USING(t.ped, FALSE) == Vehicle(hitEnt));
                if (!okHit) continue;
            }
        }
        aimLock_ = t;
        lockedPed_ = t.ped;
        return;
    }
    aimLock_ = {};
    lockedPed_ = Ped{};
}

bool Visuals::followAimLock() {
    if (!aimLock_.ped.valid() || !game::exists(aimLock_.ped) || ENTITY::IS_ENTITY_DEAD(aimLock_.ped)) return false;
    Ped self = game::me();
    Vector3 originPos = game::coords(aimLock_.ped);
    float d = game::dist(originPos, game::coords(self));
    if (!(d <= float(st_.aimMaxDist))) return false;
    bool targetChest = (st_.aimPart == 1 || st_.aimTargetChest);
    Vector3 pos = aimPointOf(aimLock_.ped, targetChest);
    float sx = 0.0f, sy = 0.0f;
    if (!game::worldToScreen(pos, &sx, &sy)) return false;
    float dx = (sx - 0.5f) * game::windowAspect(), dy = sy - 0.5f;
    float r = std::sqrt(dx * dx + dy * dy);
    if (!(r <= float(std::clamp(st_.aimFovPct, 3, 35)) * 0.01f)) return false;
    aimLock_.aim = pos;
    aimLock_.sx = sx;
    aimLock_.sy = sy;
    aimLock_.distance = d;
    aimLock_.radius = r;
    lockedPed_ = aimLock_.ped;
    return true;
}

void Visuals::settleAimShots(double now) {
    Ped self = game::me();
    for (size_t i = 0; i < aimInFlight_.size();) {
        if (now < aimInFlight_[i].due) { ++i; continue; }
        AimShot s = aimInFlight_[i];
        aimInFlight_.erase(aimInFlight_.begin() + ptrdiff_t(i));
        if (!game::exists(s.target) || ENTITY::IS_ENTITY_DEAD(s.target)) continue;
        int hp = ENTITY::GET_ENTITY_HEALTH(s.target);
        if (hp < s.hpBefore) continue;  // real bullet landed
        int next = hp > s.damage ? hp - s.damage : 0;
        ENTITY::SET_ENTITY_HEALTH(s.target, next, self, FALSE, FALSE);
        if (next == 0) {
            ENTITY::APPLY_FORCE_TO_ENTITY(s.target, 1,
                game::vec(s.dir.x * 6.0f, s.dir.y * 6.0f, s.dir.z * 2.0f + 1.5f),
                game::vec(0, 0, 0), 0, FALSE, TRUE, TRUE, FALSE, TRUE);
            if (aimLock_.ped == s.target) { aimLock_ = {}; lockedPed_ = Ped{}; }
        }
        for (auto& o : aimInFlight_) {
            if (o.target == s.target) o.hpBefore -= (hp - next);
        }
    }
}

void Visuals::fireAimShot(double now) {
    nextAimShot_ = now + 0.05;
    if (!aimLock_.ped.valid() || !game::exists(aimLock_.ped)) return;
    Ped self = game::me();
    Vector3 cam = CAM::GET_GAMEPLAY_CAM_COORD();
    Vector3 to = aimLock_.aim;
    float len = game::dist(cam, to);
    Vector3 dir = game::vec(0.0f, 1.0f, 0.0f);
    if (len > 0.001f && std::isfinite(len)) {
        dir = game::vec((to.x - cam.x) / len, (to.y - cam.y) / len, (to.z - cam.z) / len);
    }
    bool head = (st_.aimPart == 0 && !st_.aimTargetChest);
    int dmg = head ? st_.aimDamage * 2 : st_.aimDamage;
    AimShot s{aimLock_.ped, aimWeapon_, ENTITY::GET_ENTITY_HEALTH(aimLock_.ped), dmg, dir, now + 0.15};

    if (st_.aimMode == 2) {  // Direct Hit
        int next = s.hpBefore > s.damage ? s.hpBefore - s.damage : 0;
        ENTITY::SET_ENTITY_HEALTH(s.target, next, self, FALSE, FALSE);
        if (next == 0) {
            ENTITY::APPLY_FORCE_TO_ENTITY(s.target, 1,
                game::vec(dir.x * 6.0f, dir.y * 6.0f, dir.z * 2.0f + 1.5f),
                game::vec(0, 0, 0), 0, FALSE, TRUE, TRUE, FALSE, TRUE);
            if (aimLock_.ped == s.target) { aimLock_ = {}; lockedPed_ = Ped{}; }
        }
        return;
    }

    // Bullet mode: fire real bullet crossing target body + 0.15 s delayed settle check
    Vector3 from = game::vec(to.x - dir.x * 0.60f, to.y - dir.y * 0.60f, to.z - dir.z * 0.60f);
    Vector3 through = game::vec(to.x + dir.x * 1.20f, to.y + dir.y * 1.20f, to.z + dir.z * 1.20f);
    game::fireBullet(from, through, s.damage, aimWeapon_, self);
    if (int(aimInFlight_.size()) < 16) aimInFlight_.push_back(s);
}

void Visuals::updateAimAssist(double now) {
    Ped self = game::me();
    if (!game::exists(self) || ENTITY::IS_ENTITY_DEAD(self)) {
        aimCands_.clear();
        aimInFlight_.clear();
        aimLock_ = {};
        aimArmed_ = false;
        lockedPed_ = Ped{};
        return;
    }
    settleAimShots(now);
    if (now >= nextAimScan_) {
        scanAimCandidates(now);
        nextAimScan_ = now + 0.25;
    }
    if (!aimArmed_) {
        aimLock_ = {};
        lockedPed_ = Ped{};
        return;
    }
    bool shot = (now >= nextAimShot_) && (PED::IS_PED_SHOOTING(self) != FALSE);
    if (!shot && !st_.aimDrawFov && !st_.aimDrawLock) {
        aimLock_ = {};
        lockedPed_ = Ped{};
        return;
    }
    if (shot || now >= nextAimSelect_) {
        selectAimLock();
        nextAimSelect_ = now + (1.0 / 15.0);
        if (shot) fireAimShot(now);
    } else if (aimLock_.ped.valid() && !followAimLock()) {
        aimLock_ = {};
        lockedPed_ = Ped{};
        nextAimSelect_ = 0.0;
    }
}

void Visuals::drawAimOverlay(const Theme& t, float op) {
    if (!st_.aimAssist || st_.aimMode == 0 || !aimArmed_) return;
    if (st_.aimOnlyWhileAiming && !PLAYER::IS_PLAYER_FREE_AIMING(game::playerIndex())) return;
    float aspect = game::windowAspect();
    bool hasLock = aimLock_.ped.valid();

    if (st_.aimDrawFov) {
        constexpr float kTau = 6.2831853f;
        float radius = float(std::clamp(st_.aimFovPct, 3, 35)) * 0.01f;
        constexpr int kSegs = 64;
        uint32_t col = ColorUtil::withAlpha(hasLock ? t.accent2 : 0xE2E8F0FFu, op * (hasLock ? 0.85f : 0.45f));
        float px = 0.5f + radius / aspect;
        float py = 0.5f;
        for (int i = 1; i <= kSegs; ++i) {
            float a = kTau * float(i) / float(kSegs);
            float nx = 0.5f + std::cos(a) * radius / aspect;
            float ny = 0.5f + std::sin(a) * radius;
            drawLine(px, py, nx, ny, 0.0014f, col);
            px = nx; py = ny;
        }
    }

    if (st_.aimDrawLock && hasLock) {
        float x = aimLock_.sx, y = aimLock_.sy;
        float half = 0.0065f, side = half * 2.0f;
        float col = 0.0f; (void)col;
        uint32_t lockCol = ColorUtil::withAlpha(t.accent2, op * 0.95f);
        if (aimLock_.radius > half * 1.5f) {
            float end = 1.0f - (half * 1.5f) / aimLock_.radius;
            for (int i = 1; i <= 10; ++i) {
                float u = end * float(i) / 11.0f;
                float dx = 0.5f + (x - 0.5f) * u;
                float dy = 0.5f + (y - 0.5f) * u;
                drawRect(dx - 0.0011f / aspect, dy - 0.0011f, 0.0022f / aspect, 0.0022f,
                         ColorUtil::withAlpha(t.accent2, op * 0.55f));
            }
        }
        drawBox(x - half / aspect, y - half, side / aspect, side, 1, 0.0016f, lockCol);
        drawRect(x - 0.0015f / aspect, y - 0.0015f, 0.0030f / aspect, 0.0030f, ColorUtil::withAlpha(0xFFFFFFFFu, op));
    }
}

void Visuals::drawBox(float x, float y, float w, float h, int style, float thick, uint32_t col) {
    if (style == 1) {
        drawLine(x, y, x + w, y, thick, col);
        drawLine(x + w, y, x + w, y + h, thick, col);
        drawLine(x + w, y + h, x, y + h, thick, col);
        drawLine(x, y + h, x, y, thick, col);
    } else if (style == 2) {
        float cw = w * 0.28f, ch = h * 0.24f;
        drawLine(x, y, x + cw, y, thick, col);
        drawLine(x, y, x, y + ch, thick, col);
        drawLine(x + w, y, x + w - cw, y, thick, col);
        drawLine(x + w, y, x + w, y + ch, thick, col);
        drawLine(x, y + h, x + cw, y + h, thick, col);
        drawLine(x, y + h, x, y + h - ch, thick, col);
        drawLine(x + w, y + h, x + w - cw, y + h, thick, col);
        drawLine(x + w, y + h, x + w, y + h - ch, thick, col);
    }
}

void Visuals::drawArrow(float sx, float sy, uint32_t col, float size) {
    float cx = 0.5f, cy = 0.5f;
    float dx = sx - cx, dy = sy - cy;
    float l = std::sqrt(dx * dx + dy * dy);
    if (l < 1e-4f) return;
    dx /= l; dy /= l;
    float px = cx + dx * 0.38f, py = cy + dy * 0.38f;
    float nx = -dy, ny = dx;
    float pts[6] = {
        px + dx * size, py + dy * size * 1.4f,
        px - dx * size * 0.6f + nx * size * 0.65f, py - dy * size * 0.8f + ny * size * 0.9f,
        px - dx * size * 0.6f - nx * size * 0.65f, py - dy * size * 0.8f - ny * size * 0.9f
    };
    drawPoly(pts, 3, col);
}

void Visuals::drawPedEsp(const Theme& t, float op) {
    int drawn = 0;
    for (const auto& cp : peds_) {
        if (drawn >= st_.pedMaxCount) break;
        if (cp.dist > float(st_.pedMaxDist) || !game::exists(cp.ent)) continue;
        Vector3 head = cp.pos; head.z += 0.85f;
        Vector3 feet = cp.pos; feet.z -= 1.0f;
        float hx = 0, hy = 0, fx = 0, fy = 0;
        bool okH = game::worldToScreen(head, &hx, &hy);
        bool okF = game::worldToScreen(feet, &fx, &fy);
        uint32_t col = cp.dead ? 0x808090FFu : (cp.hostile ? 0xFF4455FFu : t.accent2);
        col = ColorUtil::withAlpha(col, op);
        if (!okH || !okF || !onScreen(hx, hy)) {
            if (st_.pedArrows && okH && !cp.dead) drawArrow(hx, hy, col, 0.009f);
            continue;
        }
        float bh = std::fabs(fy - hy);
        if (bh < 0.015f || bh > 0.85f) continue;
        float bw = bh * 0.42f / game::windowAspect() * 1.0f;
        float bx = hx - bw * 0.5f, by = std::min(hy, fy);
        drawBox(bx, by, bw, bh, st_.pedBoxStyle, 0.0014f, col);
        if (st_.pedHealthBar && !cp.dead) {
            float frac = std::clamp(float(cp.hp) / float(cp.maxHp), 0.0f, 1.0f);
            uint32_t hc = frac > 0.5f ? 0x3DF5A8FFu : (frac > 0.25f ? 0xFFD166FFu : 0xFF4455FFu);
            drawRect(bx - 0.0042f, by, 0.0022f, bh, ColorUtil::withAlpha(0x0A0A12CCu, op));
            drawRect(bx - 0.0042f, by + bh * (1.0f - frac), 0.0022f, bh * frac, ColorUtil::withAlpha(hc, op));
        }
        if (st_.pedDistance) {
            char b[32];
            std::snprintf(b, sizeof(b), "%s%.0fm", cp.hostile ? "! " : "", cp.dist);
            drawTextFont(b, hx, by + bh + 0.002f, 0.0108f, col, 1, 2);
        }
        if (st_.pedTracers) {
            drawLine(0.5f, 1.0f, hx, by + bh, 0.0010f, ColorUtil::withAlpha(col, op * 0.55f));
        }
        ++drawn;
    }
}

void Visuals::drawVehEsp(const Theme& t, float op) {
    int drawn = 0;
    uint32_t col = ColorUtil::withAlpha(t.accent, op);
    for (const auto& cv : vehs_) {
        if (drawn >= st_.vehMaxCount) break;
        if (cv.dist > float(st_.vehMaxDist) || !game::exists(cv.ent)) continue;
        Vector3 top = cv.pos; top.z += 1.0f;
        Vector3 bot = cv.pos; bot.z -= 0.7f;
        float tx = 0, ty = 0, bx = 0, by = 0;
        if (!game::worldToScreen(top, &tx, &ty) || !game::worldToScreen(bot, &bx, &by)) continue;
        if (!onScreen(tx, ty)) continue;
        float bh = std::fabs(by - ty);
        if (bh < 0.016f || bh > 0.75f) continue;
        float bw = bh * 1.15f / game::windowAspect();
        float x0 = tx - bw * 0.5f, y0 = std::min(ty, by);
        drawBox(x0, y0, bw, bh, st_.vehBoxStyle, 0.0014f, col);
        if (st_.vehHealthBar) {
            float frac = std::clamp(cv.engineHp / 1000.0f, 0.0f, 1.0f);
            drawRect(x0, y0 - 0.004f, bw, 0.0022f, ColorUtil::withAlpha(0x0A0A12CCu, op));
            drawRect(x0, y0 - 0.004f, bw * frac, 0.0022f, ColorUtil::withAlpha(t.ok, op));
        }
        if (st_.vehDistance) {
            char b[32];
            std::snprintf(b, sizeof(b), "VEH %.0fm", cv.dist);
            drawTextFont(b, tx, y0 + bh + 0.002f, 0.0108f, col, 1, 2);
        }
        if (st_.vehTracers) {
            drawLine(0.5f, 1.0f, tx, y0 + bh, 0.0010f, ColorUtil::withAlpha(col, op * 0.45f));
        }
        ++drawn;
    }
}

void Visuals::drawWaypoint(const Theme& t, float op) {
    if (!HUD::IS_WAYPOINT_ACTIVE()) return;
    Vector3 wp = MAP::_GET_WAYPOINT_COORDS();
    if (!std::isfinite(wp.x) || !std::isfinite(wp.y)) return;
    Vector3 me = game::coords(game::me());
    float d = std::sqrt((wp.x - me.x) * (wp.x - me.x) + (wp.y - me.y) * (wp.y - me.y));
    wp.z = me.z + 2.5f;
    float sx = 0, sy = 0;
    uint32_t col = ColorUtil::withAlpha(t.warn, op);
    if (game::worldToScreen(wp, &sx, &sy) && onScreen(sx, sy)) {
        drawRect(sx - 0.004f, sy - 0.007f, 0.008f, 0.014f, col);
        char b[32];
        std::snprintf(b, sizeof(b), "WP %.0f m", d);
        drawTextFont(b, sx, sy + 0.010f, 0.012f, col, 1, 2);
    } else if (st_.waypointArrow) {
        drawArrow(sx, sy, col, 0.011f);
    }
}

void Visuals::drawCrosshair(const Theme& t, float op) {
    if (st_.crosshairOnlyAim && !PLAYER::IS_PLAYER_FREE_AIMING(game::playerIndex())) return;
    uint32_t col = resolveColor(st_.crosshairColorIdx, t, op);
    uint32_t out = ColorUtil::withAlpha(0x000000FFu, op * 0.85f);
    const float sz = float(st_.crosshairSize) * 0.0011f;
    const float gap = float(st_.crosshairGap) * 0.0008f;
    const float th = float(st_.crosshairThick) * 0.0007f;
    const float asp = 16.0f / 9.0f;
    const float sx = sz / asp, gx = gap / asp;

    auto seg = [&](float x1, float y1, float x2, float y2) {
        if (st_.crosshairOutline) drawLine(x1, y1, x2, y2, th + 0.0014f, out);
        drawLine(x1, y1, x2, y2, th, col);
    };

    if (st_.crosshairStyle == 0 || st_.crosshairStyle == 2) {
        if (st_.crosshairOutline) drawRect(0.5f - th * 0.9f, 0.5f - th * 1.6f, th * 1.8f, th * 3.2f, out);
        drawRect(0.5f - th * 0.5f, 0.5f - th * 0.9f, th, th * 1.8f, col);
    }
    if (st_.crosshairStyle == 1 || st_.crosshairStyle == 2 || st_.crosshairStyle == 3) {
        seg(0.5f - gx - sx, 0.5f, 0.5f - gx, 0.5f);
        seg(0.5f + gx, 0.5f, 0.5f + gx + sx, 0.5f);
        seg(0.5f, 0.5f + gap, 0.5f, 0.5f + sz + gap);
        if (st_.crosshairStyle != 3) seg(0.5f, 0.5f - gap - sz, 0.5f, 0.5f - gap);
    }
    if (st_.crosshairStyle == 4) {
        drawBox(0.5f - sx, 0.5f - sz, sx * 2.0f, sz * 2.0f, 1, th, col);
    }
}

void Visuals::drawRadar(const Theme& t, float op) {
    const float szH = kRadarSizes[std::clamp(st_.radarSize, 0, 2)];
    const float aspect = game::windowAspect();
    const float szW = szH / aspect;
    const float pad = 0.018f;
    float rx = pad, ry = 0.04f;
    if (st_.radarCorner == 1) { rx = 1.0f - szW - pad; ry = 0.12f; }
    else if (st_.radarCorner == 2) { rx = pad; ry = 1.0f - szH - pad; }
    else if (st_.radarCorner == 3) { rx = 1.0f - szW - pad; ry = 1.0f - szH - pad; }

    const float cx = rx + szW * 0.5f;
    const float cy = ry + szH * 0.5f;
    const float range = kRadarRanges[std::clamp(st_.radarRange, 0, 3)];

    drawRect(rx, ry, szW, szH, ColorUtil::withAlpha(t.panelBg, op * 0.85f));
    drawBox(rx, ry, szW, szH, 1, 0.0012f, ColorUtil::withAlpha(t.border, op * 0.85f));
    drawLine(cx, ry, cx, ry + szH, 0.0007f, ColorUtil::withAlpha(t.textMuted, op * 0.25f));
    drawLine(rx, cy, rx + szW, cy, 0.0007f, ColorUtil::withAlpha(t.textMuted, op * 0.25f));

    Ped self = game::me();
    Vector3 me = game::coords(self);
    float yaw = 0.0f;
    if (st_.radarRotate) {
        Vector3 dir = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
        yaw = std::atan2(dir.y, dir.x) - 1.5707963f;
    }
    const float cs = std::cos(-yaw), sn = std::sin(-yaw);

    auto plot = [&](Vector3 p, uint32_t col, float dotH) {
        float dx = (p.x - me.x) / range;
        float dy = (p.y - me.y) / range;
        float rxp = dx * cs - dy * sn;
        float ryp = dx * sn + dy * cs;
        rxp = std::clamp(rxp, -0.96f, 0.96f);
        ryp = std::clamp(ryp, -0.96f, 0.96f);
        float px = cx + rxp * (szW * 0.5f);
        float py = cy - ryp * (szH * 0.5f);
        float dotW = dotH / aspect;
        drawRect(px - dotW * 0.5f, py - dotH * 0.5f, dotW, dotH, col);
    };

    if (st_.radarVehicles) {
        for (const auto& cv : vehs_) plot(cv.pos, ColorUtil::withAlpha(t.accent, op * 0.85f), 0.0055f);
    }
    if (st_.radarPeds) {
        for (const auto& cp : peds_) {
            uint32_t c = cp.hostile ? 0xFF4455FFu : (cp.dead ? 0x707080FFu : 0x3DF5A8FFu);
            plot(cp.pos, ColorUtil::withAlpha(c, op), 0.0050f);
        }
    }
    if (st_.radarWaypoint && HUD::IS_WAYPOINT_ACTIVE()) {
        plot(MAP::_GET_WAYPOINT_COORDS(), ColorUtil::withAlpha(t.warn, op), 0.0072f);
    }
    // Player center marker
    drawRect(cx - 0.0022f, cy - 0.0038f, 0.0044f, 0.0076f, ColorUtil::withAlpha(0xFFFFFFFFu, op));
}

void Visuals::drawSpeedo(const Theme& t, float op) {
    if (!speedoInVeh_) return;
    int u = std::clamp(st_.speedoUnits, 0, 2);
    float val = speedoShown_ * kUnitPerMps[u];
    float pk = speedoPeak_ * kUnitPerMps[u];
    const float sc = cfg_.cfg().scale;
    const float pw = 0.115f * sc, ph = 0.072f * sc;
    float px = 1.0f - pw - 0.022f, py = 1.0f - ph - 0.032f;
    if (st_.speedoPlace == 1) { px = 0.5f - pw * 0.5f; py = 1.0f - ph - 0.032f; }
    else if (st_.speedoPlace == 2) { px = 1.0f - pw - 0.022f; py = 0.065f; }

    drawRect(px, py, pw, ph, ColorUtil::withAlpha(t.panelBg, op * 0.90f));
    drawRect(px, py, 0.0026f, ph, ColorUtil::withAlpha(t.accent2, op));
    char num[16], peak[32];
    std::snprintf(num, sizeof(num), "%.0f", val);
    std::snprintf(peak, sizeof(peak), "PEAK %.0f %s", pk, kUnitLbl[u]);
    drawTextFont(num, px + pw * 0.52f, py + ph * 0.08f, 0.034f * sc, ColorUtil::withAlpha(t.textSelected, op), 1, 1);
    drawTextFont(kUnitLbl[u], px + pw - 0.008f, py + ph * 0.18f, 0.0115f * sc, ColorUtil::withAlpha(t.accent, op), 2, 2);
    drawTextFont(peak, px + pw * 0.5f, py + ph * 0.72f, 0.0105f * sc, ColorUtil::withAlpha(t.textDim, op), 1, 2);
}

void Visuals::render(bool /*menuOpen*/, bool cleanMode, const HudSnapshot& /*hud*/) {
    if (cleanMode && !st_.showInClean) return;
    if (!game::exists(game::me())) return;
    const Theme& t = cfg_.theme();
    const float op = std::clamp(float(st_.opacityPct) / 100.0f, 0.15f, 1.0f);

    if (st_.pedEsp) drawPedEsp(t, op);
    if (st_.vehEsp) drawVehEsp(t, op);
    if (st_.waypointMarker) drawWaypoint(t, op);
    if (st_.radar) drawRadar(t, op);
    if (st_.crosshair) drawCrosshair(t, op);
    if (st_.speedo) drawSpeedo(t, op);
    drawAimOverlay(t, op);
}

}  // namespace vf
