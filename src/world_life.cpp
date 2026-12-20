#include "world_life.h"
#include <algorithm>
#include <cctype>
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

struct AnimEntry { uint32_t hash; uint8_t group; const char* name; };
#include "animations_data.inc"
constexpr int kAnimCount = int(sizeof(kAnims) / sizeof(kAnims[0]));
constexpr int kAnimGroupCount = int(sizeof(kGroups) / sizeof(kGroups[0]));

#include "items_catalog.inc"
constexpr int kItemCatCount = int(sizeof(kItemCats) / sizeof(kItemCats[0]));
constexpr int kItemCount = int(sizeof(kItems) / sizeof(kItems[0]));

constexpr uint64_t kGiveItemAsync = 0x5E628E9F8B7E1C49ull;  // fallback probe guarded by nativeOk
constexpr uint64_t kCollCat = 0xE5A161098DA2AD0Dull;
constexpr uint64_t kCollFound = 0xB2C37E9607C2C225ull;
constexpr uint64_t kCollAddFound = 0x0C793668C159D1A9ull;

const uint32_t kBgWeapons[] = {
    0x5DD5E66Du,  // Carbine Rifle
    0x9B877501u,  // Pump Shotgun
    0x298D4E30u,  // Compact SMG
    0x5875B5DCu,  // Pistol
    0x40C2BFB8u,  // RPG
    0x00000000u,  // Melee / Unarmed
};

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(unsigned char(s[a]))) ++a;
    while (b > a && std::isspace(unsigned char(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

inline float toRad(float v) { return game::rotIsDegrees() ? v * 0.01745329252f : v; }
inline float toGameRot(float deg) { return game::rotIsDegrees() ? deg : deg * 0.01745329252f; }

}  // namespace

WorldLife::WorldLife(ConfigManager& cfg, DataCatalog& cat, UiRenderer& ui)
    : cfg_(cfg), cat_(cat), ui_(ui) {}

void WorldLife::init() {
    loadHashRecent();
}

const std::vector<std::string>& WorldLife::bgWeaponNames() {
    static const std::vector<std::string> v = {"Assault Rifle", "Shotgun", "SMG", "Pistol", "Heavy / RPG", "Unarmed / Melee"};
    return v;
}

const std::vector<std::string>& WorldLife::hashKindNames() {
    static const std::vector<std::string> v = {"Auto", "Vehicle", "Ped", "Object", "Weapon", "Vehicle Part", "Item"};
    return v;
}

void WorldLife::turnOffAll() {
    setSpooner(false);
    st_.npcMarker = false;
}

void WorldLife::onUnload() {
    setSpooner(false);
}

// =========================================================================
// Animations (1,424 scenarios)
// =========================================================================
std::vector<AnimGroupInfo> WorldLife::animGroups() {
    std::vector<AnimGroupInfo> out;
    for (int g = 0; g < kAnimGroupCount; ++g) {
        int cnt = 0;
        for (int i = 0; i < kAnimCount; ++i) if (kAnims[i].group == g) ++cnt;
        if (cnt > 0) out.push_back({g, kGroups[g], cnt});
    }
    return out;
}

std::vector<AnimItemInfo> WorldLife::animsInGroup(int group) {
    std::vector<AnimItemInfo> out;
    for (int i = 0; i < kAnimCount; ++i) {
        if (kAnims[i].group == group) out.push_back({kAnims[i].hash, kAnims[i].name, kAnims[i].group});
    }
    return out;
}

std::vector<AnimItemInfo> WorldLife::searchAnims(const std::string& q, int maxOut) {
    std::vector<AnimItemInfo> out;
    std::string ql = toLower(q);
    for (int i = 0; i < kAnimCount && int(out.size()) < maxOut; ++i) {
        if (ql.empty() || toLower(kAnims[i].name).find(ql) != std::string::npos ||
            toLower(kGroups[kAnims[i].group]).find(ql) != std::string::npos) {
            out.push_back({kAnims[i].hash, kAnims[i].name, kAnims[i].group});
        }
    }
    return out;
}

void WorldLife::playAnimation(uint32_t hash, const std::string& name) {
    lastAnimHash_ = hash;
    lastAnimName_ = name;
    Ped self = game::me();
    std::vector<Ped> targets;
    if (st_.animTarget == 0) {
        if (game::exists(self)) targets.push_back(self);
    } else {
        auto nearby = game::nearbyPeds(25.0f, 32);
        for (const Ped& p : nearby) {
            if (!PED::IS_PED_HUMAN(p)) continue;
            targets.push_back(p);
            if (st_.animTarget == 1) break;
        }
    }
    if (targets.empty()) {
        ui_.pushToast("Animation", "No target ped found.", ToastKind::Warning);
        return;
    }
    for (const Ped& p : targets) {
        TASK::CLEAR_PED_TASKS(p, TRUE, FALSE);
        if (st_.animMethod == 0) {
            TASK::TASK_START_SCENARIO_IN_PLACE_HASH(p, hash, -1, st_.animIntro ? TRUE : FALSE, 0, -1.0f, FALSE);
        } else {
            TASK::TASK_START_SCENARIO_AT_POSITION(p, hash, game::coords(p), game::heading(p), -1, FALSE, TRUE, 0, -1.0f, FALSE);
        }
    }
    ui_.pushToast("Animation", name, ToastKind::Success, 2.5f);
}

void WorldLife::stopAnimation() {
    Ped self = game::me();
    if (st_.animTarget == 0) {
        if (game::exists(self)) TASK::CLEAR_PED_TASKS(self, TRUE, FALSE);
    } else {
        for (const Ped& p : game::nearbyPeds(25.0f, 32)) TASK::CLEAR_PED_TASKS(p, TRUE, FALSE);
    }
    ui_.pushToast("Animation", "Stopped.", ToastKind::Info, 2.0f);
}

void WorldLife::replayLastAnimation() {
    if (!lastAnimHash_) { ui_.pushToast("Animation", "Nothing played yet.", ToastKind::Warning); return; }
    playAnimation(lastAnimHash_, lastAnimName_);
}

void WorldLife::playRandomAnimation() {
    int idx = rand() % kAnimCount;
    playAnimation(kAnims[idx].hash, kAnims[idx].name);
}

// =========================================================================
// Items (1,627 story inventory items)
// =========================================================================
std::vector<std::string> WorldLife::itemCategories() {
    std::vector<std::string> out;
    for (int i = 0; i < kItemCatCount; ++i) out.push_back(kItemCats[i]);
    return out;
}

std::vector<GameItemInfo> WorldLife::itemsInCategory(int cat) {
    std::vector<GameItemInfo> out;
    for (int i = 0; i < kItemCount; ++i) {
        if (kItems[i].cat == cat) out.push_back({kItems[i].hash, kItems[i].name, kItems[i].desc, kItems[i].cat});
    }
    return out;
}

std::vector<GameItemInfo> WorldLife::searchItems(const std::string& q, int maxOut) {
    std::vector<GameItemInfo> out;
    std::string ql = toLower(q);
    for (int i = 0; i < kItemCount && int(out.size()) < maxOut; ++i) {
        if (ql.empty() || toLower(kItems[i].name).find(ql) != std::string::npos ||
            toLower(kItemCats[kItems[i].cat]).find(ql) != std::string::npos) {
            out.push_back({kItems[i].hash, kItems[i].name, kItems[i].desc, kItems[i].cat});
        }
    }
    return out;
}

void WorldLife::giveCatalogItem(uint32_t hash, const std::string& name) {
    Ped self = game::me();
    if (!game::exists(self)) return;
    int amt = std::clamp(st_.itemGiveAmount, 1, 99);
    // Mark collectable found when tracked by the game's registry
    bool marked = false;
    if (st_.itemMarkFound && game::nativeOk(kCollCat) && game::nativeOk(kCollFound) && game::nativeOk(kCollAddFound)) {
        if (vh::invoke<uint32_t>(kCollCat, hash) != 0 && vh::invoke<int>(kCollFound, hash) == 0) {
            vh::invoke<void>(kCollAddFound, hash, 1);
            marked = true;
        }
    }
    // Also attempt via ViceHook giveWeapon for weapons/tools
    giveWeapon(self, hash);
    ui_.pushToast("Item", name + (marked ? " (marked found)" : " (requested x" + std::to_string(amt) + ")"), ToastKind::Success);
}

// =========================================================================
// Bodyguards
// =========================================================================
void WorldLife::addGuardInternal(const Ped& p) {
    if (!game::exists(p)) return;
    Ped self = game::me();
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(p, TRUE, TRUE);
    ENTITY::SET_ENTITY_INVINCIBLE(p, st_.bgInvincible ? TRUE : FALSE);
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p, TRUE);
    PED::SET_PED_KEEP_TASK(p, TRUE);
    uint32_t grp = vh::invoke<uint32_t>(0x9D26A0FB82422FB7ull, self);
    if (grp) vh::invoke<void>(0x7D62226D37F58B53ull, p, grp);
    uint32_t w = kBgWeapons[std::clamp(st_.bgWeaponPreset, 0, 5)];
    if (w) {
        giveWeapon(p, w);
    }
    guards_.push_back(p);
}

void WorldLife::spawnBodyguard(uint64_t modelKey, const std::string& label) {
    if (guardCount() >= 7) {
        ui_.pushToast("Bodyguards", "Squad limit reached (7 max).", ToastKind::Warning);
        return;
    }
    if (modelKey == 0) {
        // Pick a non-police ped from catalog when available, fallback to player's own model
        for (const auto& e : cat_.peds()) {
            std::string lc = toLower(e.category + " " + e.name);
            if (lc.find("cop") == std::string::npos && lc.find("swat") == std::string::npos &&
                lc.find("police") == std::string::npos && lc.find("animal") == std::string::npos) {
                modelKey = e.key;
                break;
            }
        }
        if (!modelKey) modelKey = game::modelOf(game::me());
    }
    jobs::post("Spawn Bodyguard", [this, modelKey, label]() {
        Ped self = game::me();
        if (!game::exists(self)) return;
        Vector3 p = game::coords(self);
        float hd = game::heading(self);
        float ang = hd + 1.57f * float((guards_.size() % 4) + 1);
        Vector3 pos = game::vec(p.x + std::cos(ang) * 2.5f, p.y + std::sin(ang) * 2.5f, p.z);
        Ped gp{};
        if (!game::createPedAt(modelKey, pos, hd, &gp)) {
            ui_.pushToast("Bodyguards", "Failed to spawn guard.", ToastKind::Error);
            return;
        }
        addGuardInternal(gp);
        ui_.pushToast("Bodyguard Hired", label + " (" + std::to_string(guardCount()) + "/7)", ToastKind::Success);
    });
}

void WorldLife::teleportGuardsToMe() {
    Ped self = game::me();
    Vector3 p = game::coords(self);
    int idx = 0;
    for (const Ped& g : guards_) {
        if (!game::exists(g)) continue;
        float a = float(idx++) * 1.1f;
        game::teleportImmediate(g, game::vec(p.x + std::cos(a) * 2.2f, p.y + std::sin(a) * 2.2f, p.z + 0.1f));
    }
    ui_.pushToast("Bodyguards", "Squad regrouped.", ToastKind::Info);
}

void WorldLife::healGuards() {
    for (const Ped& g : guards_) {
        if (!game::exists(g)) continue;
        int mx = ENTITY::GET_ENTITY_MAX_HEALTH(g, FALSE);
        ENTITY::SET_ENTITY_HEALTH(g, mx > 0 ? mx : 200, Entity(), FALSE, FALSE);
        ENTITY::SET_ENTITY_INVINCIBLE(g, st_.bgInvincible ? TRUE : FALSE);
    }
    ui_.pushToast("Bodyguards", "All guards healed.", ToastKind::Success);
}

void WorldLife::attackAimedWithGuards() {
    Ped tgt = game::aimedPed();
    if (!game::exists(tgt) || isBodyguard(tgt)) {
        ui_.pushToast("Bodyguards", "Aim at a target ped first.", ToastKind::Warning);
        return;
    }
    for (const Ped& g : guards_) {
        if (game::exists(g)) TASK::TASK_COMBAT_PED(g, tgt, 0, 16, 0, 0);
    }
    ui_.pushToast("Bodyguards", "Attacking aimed target!", ToastKind::Warning);
}

void WorldLife::attackHostilesWithGuards() {
    Ped self = game::me();
    Ped foe{};
    for (const Ped& p : game::nearbyPeds(60.0f, 32)) {
        if (!isBodyguard(p) && PED::IS_PED_IN_COMBAT(p, self)) { foe = p; break; }
    }
    if (!game::exists(foe)) {
        ui_.pushToast("Bodyguards", "No hostile peds nearby.", ToastKind::Info);
        return;
    }
    for (const Ped& g : guards_) {
        if (game::exists(g)) TASK::TASK_COMBAT_PED(g, foe, 0, 16, 0, 0);
    }
    ui_.pushToast("Bodyguards", "Engaging hostile!", ToastKind::Warning);
}

void WorldLife::clearGuardsTasks() {
    Ped self = game::me();
    for (const Ped& g : guards_) {
        if (!game::exists(g)) continue;
        TASK::CLEAR_PED_TASKS(g, TRUE, FALSE);
        TASK::TASK_FOLLOW_TO_OFFSET_OF_ENTITY(g, self, game::vec(0, -st_.bgFollowDist, 0), 2.5f, -1, 1.8f, TRUE, FALSE, FALSE, FALSE, FALSE);
    }
}

void WorldLife::deleteAllGuards() {
    int n = 0;
    for (Ped& g : guards_) {
        Entity e = g;
        if (game::deleteEntity(e)) ++n;
    }
    guards_.clear();
    ui_.pushToast("Bodyguards", "Removed " + std::to_string(n) + " guard(s).", ToastKind::Info);
}

int WorldLife::guardCount() const {
    int c = 0;
    for (const Ped& g : guards_) if (game::exists(g)) ++c;
    return c;
}

bool WorldLife::isBodyguard(const Entity& e) const {
    for (const Ped& g : guards_) if (g == e) return true;
    return false;
}

void WorldLife::updateGuards(Ped self, double now) {
    if (guards_.empty() || now < nextGuardTick_) return;
    nextGuardTick_ = now + 1.0;

    guards_.erase(std::remove_if(guards_.begin(), guards_.end(), [](const Ped& g) { return !game::exists(g); }),
                  guards_.end());
    Vector3 mePos = game::coords(self);
    Vehicle myVeh = game::currentVehicle();

    for (size_t i = 0; i < guards_.size(); ++i) {
        Ped g = guards_[i];
        ENTITY::SET_ENTITY_INVINCIBLE(g, st_.bgInvincible ? TRUE : FALSE);
        float d = game::dist(game::coords(g), mePos);
        if (d > 45.0f) {
            float a = float(i) * 1.1f;
            game::teleportImmediate(g, game::vec(mePos.x + std::cos(a) * 2.5f, mePos.y + std::sin(a) * 2.5f, mePos.z + 0.1f));
        }
        if (game::exists(myVeh) && !PED::IS_PED_IN_ANY_VEHICLE(g, FALSE, FALSE, FALSE) && i < 3) {
            PED::SET_PED_INTO_VEHICLE(g, myVeh, int(i));
        } else if (!game::exists(myVeh) && !PED::IS_PED_IN_COMBAT(g, Entity())) {
            float side = (i % 2 == 0) ? -1.4f : 1.4f;
            float back = -st_.bgFollowDist - float(i / 2) * 1.6f;
            TASK::TASK_FOLLOW_TO_OFFSET_OF_ENTITY(g, self, game::vec(side, back, 0.0f), 2.5f, -1, 1.8f, TRUE, FALSE, FALSE, FALSE, FALSE);
        }
    }
}

// =========================================================================
// NPC Inspector
// =========================================================================
void WorldLife::npcNext(int dir) {
    npcList_ = game::nearbyPeds(float(st_.npcRadius), 64);
    if (npcList_.empty()) {
        npcSel_ = Ped{};
        ui_.pushToast("NPC Inspector", "No peds nearby.", ToastKind::Warning);
        return;
    }
    int cur = -1;
    for (size_t i = 0; i < npcList_.size(); ++i) if (npcList_[i] == npcSel_) { cur = int(i); break; }
    cur = (cur < 0) ? 0 : (cur + dir + int(npcList_.size())) % int(npcList_.size());
    npcSel_ = npcList_[size_t(cur)];
    ui_.pushToast("NPC Selected", npcStatus(), ToastKind::Info, 2.2f);
}

void WorldLife::npcSelectAimed() {
    Ped p = game::aimedPed();
    if (!game::exists(p)) { ui_.pushToast("NPC Inspector", "Aim at a ped first.", ToastKind::Warning); return; }
    npcSel_ = p;
    ui_.pushToast("NPC Selected", npcStatus(), ToastKind::Success, 2.2f);
}

std::string WorldLife::npcStatus() const {
    if (!game::exists(npcSel_)) return "None";
    float d = game::dist(game::coords(npcSel_), game::coords(game::me()));
    char buf[64];
    std::snprintf(buf, sizeof(buf), "HP %d | %.0f m", ENTITY::GET_ENTITY_HEALTH(npcSel_), d);
    return buf;
}

void WorldLife::npcTeleportTo() {
    if (!game::exists(npcSel_)) return;
    Vector3 c = game::coords(npcSel_);
    game::teleportImmediate(game::mover(), game::vec(c.x, c.y, c.z + 1.0f));
}
void WorldLife::npcBringToMe() {
    if (!game::exists(npcSel_)) return;
    Vector3 c = game::coords(game::me());
    game::teleportImmediate(npcSel_, game::vec(c.x + 1.8f, c.y, c.z + 0.1f));
}
void WorldLife::npcFreeze(bool on) {
    if (!game::exists(npcSel_)) return;
    ENTITY::FREEZE_ENTITY_POSITION(npcSel_, on ? TRUE : FALSE);
}
void WorldLife::npcKill() {
    if (!game::exists(npcSel_)) return;
    ENTITY::SET_ENTITY_HEALTH(npcSel_, 0, game::me(), FALSE, FALSE);
}
void WorldLife::npcRevive() {
    if (!game::exists(npcSel_)) return;
    int mx = ENTITY::GET_ENTITY_MAX_HEALTH(npcSel_, FALSE);
    ENTITY::SET_ENTITY_HEALTH(npcSel_, mx > 0 ? mx : 200, Entity(), FALSE, FALSE);
    TASK::CLEAR_PED_TASKS_IMMEDIATELY(npcSel_, TRUE, FALSE);
}
void WorldLife::npcExplodeHead() {
    if (!game::exists(npcSel_)) return;
    PED::EXPLODE_PED_HEAD(npcSel_, 0x5DD5E66Du);
}
void WorldLife::npcDisarm() {
    if (!game::exists(npcSel_)) return;
    WEAPON::_REMOVE_ALL_PED_AMMO(npcSel_);
}
void WorldLife::npcGiveRifle() {
    if (!game::exists(npcSel_)) return;
    giveWeapon(npcSel_, 0x5DD5E66Du);
}
void WorldLife::npcRecruitGuard() {
    if (!game::exists(npcSel_) || isBodyguard(npcSel_)) return;
    addGuardInternal(npcSel_);
    ui_.pushToast("Bodyguards", "NPC recruited to squad!", ToastKind::Success);
}
void WorldLife::npcBecome() {
    if (!game::exists(npcSel_)) return;
    Ped t = npcSel_;
    jobs::post("Play As NPC", [this, t]() {
        bool ok = game::changePlayerPed(t, false);
        ui_.pushToast("NPC Inspector", ok ? "Now playing as NPC!" : "Switch refused.", ok ? ToastKind::Success : ToastKind::Warning);
    });
}
void WorldLife::npcDelete() {
    if (!game::exists(npcSel_)) return;
    Entity e = npcSel_;
    game::deleteEntity(e);
    npcSel_ = Ped{};
}

// =========================================================================
// Hash Spawner
// =========================================================================
void WorldLife::loadHashRecent() {
    hashRecent_.clear();
    std::ifstream in(cfg_.recentHashPath());
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::stringstream ss(line);
        std::string ks, vs, lb;
        if (!std::getline(ss, ks, '|') || !std::getline(ss, vs, '|')) continue;
        std::getline(ss, lb, '|');
        HashRecentEntry e;
        e.kind = std::atoi(ks.c_str());
        e.value = std::strtoull(vs.c_str(), nullptr, 16);
        e.label = lb;
        if (e.value) hashRecent_.push_back(std::move(e));
    }
}

void WorldLife::saveHashRecent() const {
    std::ofstream out(cfg_.recentHashPath(), std::ios::trunc);
    if (!out) return;
    for (const auto& e : hashRecent_) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%016llX", static_cast<unsigned long long>(e.value));
        out << e.kind << "|" << buf << "|" << e.label << "\n";
    }
}

void WorldLife::pushHashRecent(int kind, uint64_t value, const std::string& label) {
    hashRecent_.erase(std::remove_if(hashRecent_.begin(), hashRecent_.end(),
                                     [&](const HashRecentEntry& r) { return r.value == value && r.kind == kind; }),
                      hashRecent_.end());
    hashRecent_.insert(hashRecent_.begin(), {kind, value, label});
    if (hashRecent_.size() > 20) hashRecent_.resize(20);
    saveHashRecent();
    ui_.requestPageRebuild("hash_spawner");
}

void WorldLife::promptAndSpawnHash() {
    ui_.openTextPrompt("Enter model name, 0xHASH, or 16-digit key:", "", [this](const std::string& txt) {
        runHashInput(txt);
    }, 64);
}

void WorldLife::runHashInput(const std::string& raw) {
    std::string s = trim(raw);
    if (s.empty()) return;
    uint64_t val = 0;
    bool isNumeric = false;
    bool wide = false;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        val = std::strtoull(s.c_str() + 2, nullptr, 16);
        isNumeric = true;
        wide = (s.size() - 2) > 8;
    } else if (!s.empty() && (s[0] == '-' || std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); }))) {
        if (s[0] == '-') val = uint64_t(uint32_t(int32_t(std::strtoll(s.c_str(), nullptr, 10))));
        else { val = std::strtoull(s.c_str(), nullptr, 10); wide = val > 0xFFFFFFFFull; }
        isNumeric = true;
    }
    if (!isNumeric) {
        std::string low = toLower(s);
        // Try catalog lookup first
        for (const auto& v : cat_.vehicles()) if (toLower(v.name) == low || toLower(v.display) == low) { val = v.key; wide = true; break; }
        if (!val) for (const auto& p : cat_.peds()) if (toLower(p.name) == low || toLower(p.display) == low) { val = p.key; wide = true; break; }
        if (!val) for (const auto& o : cat_.objects()) if (toLower(o.name) == low || toLower(o.display) == low) { val = o.key; wide = true; break; }
        if (!val) {
            if (st_.hashForceKind >= 4) val = game::joaat(s.c_str());
            else { val = modelKey64(s); wide = true; }
        }
    }
    int kind = st_.hashForceKind;
    if (kind == 0) {
        if (!wide) kind = 4;  // default 32-bit hash -> weapon/item
        else kind = 1;        // default 64-bit key -> try vehicle, then ped, then object
    }
    jobs::post("Hash Spawn", [this, kind, val, s, wide]() {
        Ped me = game::me();
        Vector3 p = game::coords(me);
        float hd = game::heading(me);
        Vector3 ahead = game::vec(p.x - std::sin(hd) * 4.5f, p.y + std::cos(hd) * 4.5f, p.z + 0.5f);
        if (kind == 4) {
            giveWeapon(me, uint32_t(val));
            pushHashRecent(4, val, s);
            ui_.pushToast("Hash Spawner", "Gave weapon: " + s, ToastKind::Success);
            return;
        }
        if (kind == 5) {
            Vehicle v = game::currentVehicle();
            bool ok = game::exists(v) && addVehiclePart(v, uint32_t(val));
            if (ok) pushHashRecent(5, val, s);
            ui_.pushToast("Hash Spawner", ok ? ("Added part: " + s) : "Failed to add part.", ok ? ToastKind::Success : ToastKind::Warning);
            return;
        }
        if (kind == 6) {
            giveCatalogItem(uint32_t(val), s);
            pushHashRecent(6, val, s);
            return;
        }
        if (!game::loadModel(val, 4000)) {
            ui_.pushToast("Hash Spawner", "Model did not load: " + s, ToastKind::Error);
            return;
        }
        if (kind == 1) {
            Vehicle nv{};
            if (spawnVehicle(val, ahead, hd, &nv) && game::exists(nv)) {
                VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(nv, FALSE, 0, FALSE);
                pushHashRecent(1, val, s);
                ui_.pushToast("Spawned Vehicle", s, ToastKind::Success);
                game::releaseModel(val);
                return;
            }
            if (st_.hashForceKind != 0) { game::releaseModel(val); ui_.pushToast("Hash Spawner", "Not a vehicle.", ToastKind::Warning); return; }
        }
        if (kind == 2 || (st_.hashForceKind == 0 && wide)) {
            Ped np{};
            if (spawnPed(val, ahead, hd, &np) && game::exists(np)) {
                pushHashRecent(2, val, s);
                ui_.pushToast("Spawned Ped", s, ToastKind::Success);
                game::releaseModel(val);
                return;
            }
        }
        Object obj{};
        bool okObj = spawnObject(val, ahead, &obj) && game::exists(obj);
        game::releaseModel(val);
        if (okObj) {
            pushHashRecent(3, val, s);
            ui_.pushToast("Spawned Object", s, ToastKind::Success);
        } else {
            ui_.pushToast("Hash Spawner", "Nothing spawned for " + s, ToastKind::Warning);
        }
    });
}

void WorldLife::rerunHashRecent(size_t idx) {
    if (idx >= hashRecent_.size()) return;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(hashRecent_[idx].value));
    int old = st_.hashForceKind;
    st_.hashForceKind = hashRecent_[idx].kind;
    runHashInput(buf);
    st_.hashForceKind = old;
}

// =========================================================================
// Spooner Mode (Free-cam placement, grab, rotate, freeze, clone, delete)
// =========================================================================
void WorldLife::destroySpoonerCam() {
    if (spoonerCam_ != -1) {
        CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
        CAM::SET_CAM_ACTIVE(spoonerCam_, FALSE);
        CAM::DESTROY_CAM(spoonerCam_, FALSE);
        spoonerCam_ = -1;
    }
}

void WorldLife::setSpooner(bool on) {
    if (on == st_.spoonerActive && (on == (spoonerCam_ != -1))) return;
    st_.spoonerActive = on;
    if (on) {
        spoonerPos_ = CAM::GET_FINAL_RENDERED_CAM_COORD();
        Vector3 r = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
        spoonerPitch_ = toRad(r.x);
        spoonerYaw_ = toRad(r.z);
        int c = CAM::CREATE_CAMERA_WITH_PARAMS(0x5B289B21u, spoonerPos_, r, 60.0f, TRUE, 2);
        if (c == 0 || c == -1) c = CAM::CREATE_CAMERA(0x5B289B21u, TRUE);
        if (c != 0 && c != -1) {
            spoonerCam_ = c;
            CAM::SET_CAM_COORD(spoonerCam_, spoonerPos_, FALSE);
            CAM::SET_CAM_ROT(spoonerCam_, r, 2, FALSE);
            CAM::SET_CAM_ACTIVE(spoonerCam_, TRUE);
            CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
        }
        ui_.pushToast("Spooner Mode ON", "WASD fly, Space/Ctrl up/down, Q/E rotate, G aim-pick.", ToastKind::Success);
    } else {
        spoonerHolding_ = false;
        destroySpoonerCam();
    }
}

void WorldLife::updateSpooner(float dt, bool menuOpen) {
    if (!st_.spoonerActive) return;
    if (spoonerCam_ == -1) return;

    if (!menuOpen && !ui_.isTypingSearch()) {
        // Mouse look via rendered delta/pad
        VhPad pad{};
        if (getPadState(&pad)) {
            if (std::abs(pad.thumbRX) > 6000) spoonerYaw_ -= (float(pad.thumbRX) / 32768.0f) * 2.2f * dt;
            if (std::abs(pad.thumbRY) > 6000) spoonerPitch_ = std::clamp(spoonerPitch_ + (float(pad.thumbRY) / 32768.0f) * 1.6f * dt, -1.4f, 1.4f);
        }
        if (GetAsyncKeyState(VK_LEFT) & 0x8000) spoonerYaw_ += 1.6f * dt;
        if (GetAsyncKeyState(VK_RIGHT) & 0x8000) spoonerYaw_ -= 1.6f * dt;
        if (GetAsyncKeyState(VK_UP) & 0x8000) spoonerPitch_ = std::clamp(spoonerPitch_ + 1.2f * dt, -1.4f, 1.4f);
        if (GetAsyncKeyState(VK_DOWN) & 0x8000) spoonerPitch_ = std::clamp(spoonerPitch_ - 1.2f * dt, -1.4f, 1.4f);

        Vector3 fwd = game::vec(-std::sin(spoonerYaw_) * std::cos(spoonerPitch_),
                                std::cos(spoonerYaw_) * std::cos(spoonerPitch_),
                                std::sin(spoonerPitch_));
        Vector3 right = game::vec(std::cos(spoonerYaw_), std::sin(spoonerYaw_), 0.0f);
        float sp = 14.0f * st_.spoonerSpeed;
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000) sp *= 3.5f;
        if (GetAsyncKeyState(VK_MENU) & 0x8000) sp *= 0.25f;
        if (GetAsyncKeyState('W') & 0x8000) { spoonerPos_.x += fwd.x * sp * dt; spoonerPos_.y += fwd.y * sp * dt; spoonerPos_.z += fwd.z * sp * dt; }
        if (GetAsyncKeyState('S') & 0x8000) { spoonerPos_.x -= fwd.x * sp * dt; spoonerPos_.y -= fwd.y * sp * dt; spoonerPos_.z -= fwd.z * sp * dt; }
        if (GetAsyncKeyState('D') & 0x8000) { spoonerPos_.x += right.x * sp * dt; spoonerPos_.y += right.y * sp * dt; }
        if (GetAsyncKeyState('A') & 0x8000) { spoonerPos_.x -= right.x * sp * dt; spoonerPos_.y -= right.y * sp * dt; }
        if (GetAsyncKeyState(VK_SPACE) & 0x8000) spoonerPos_.z += sp * dt;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) spoonerPos_.z -= sp * dt;

        // Grab / drag selected entity in front of camera
        if (spoonerHolding_ && game::exists(spoonerSel_)) {
            Vector3 tgt = game::vec(spoonerPos_.x + fwd.x * st_.spoonerDist,
                                    spoonerPos_.y + fwd.y * st_.spoonerDist,
                                    spoonerPos_.z + fwd.z * st_.spoonerDist);
            game::teleportImmediate(spoonerSel_, tgt);
            Vector3 er = ENTITY::GET_ENTITY_ROTATION(spoonerSel_, 2);
            if (GetAsyncKeyState('Q') & 0x8000) er.z += toGameRot(90.0f * dt);
            if (GetAsyncKeyState('E') & 0x8000) er.z -= toGameRot(90.0f * dt);
            if (GetAsyncKeyState('Z') & 0x8000) st_.spoonerDist = std::max(2.0f, st_.spoonerDist - 8.0f * dt);
            if (GetAsyncKeyState('X') & 0x8000) st_.spoonerDist = std::min(60.0f, st_.spoonerDist + 8.0f * dt);
            ENTITY::SET_ENTITY_ROTATION(spoonerSel_, er, 2, TRUE);
        }
    }

    CAM::SET_CAM_COORD(spoonerCam_, spoonerPos_, FALSE);
    Vector3 rot = game::vec(toGameRot(spoonerPitch_ * 57.2957795f), 0.0f, toGameRot(spoonerYaw_ * 57.2957795f));
    CAM::SET_CAM_ROT(spoonerCam_, rot, 2, FALSE);
}

void WorldLife::spoonerSelectAimed() {
    Vector3 at{};
    Entity hit{};
    if (game::aimHit(&at, &hit) && game::exists(hit) && hit != game::me()) {
        spoonerSel_ = hit;
        spoonerHolding_ = true;
        ui_.pushToast("Spooner", "Grabbed aimed entity!", ToastKind::Success);
    } else {
        ui_.pushToast("Spooner", "No entity under crosshair.", ToastKind::Warning);
    }
}

void WorldLife::spoonerSpawnObject(uint64_t key, const std::string& label) {
    jobs::post("Spooner Object", [this, key, label]() {
        Vector3 base = st_.spoonerActive ? spoonerPos_ : CAM::GET_FINAL_RENDERED_CAM_COORD();
        Vector3 d = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
        Vector3 pos = game::vec(base.x + d.x * st_.spoonerDist, base.y + d.y * st_.spoonerDist, base.z + d.z * st_.spoonerDist);
        Entity e{};
        if (!game::createObjectAt(key, pos, !st_.spoonerFreezeNew, &e)) {
            ui_.pushToast("Spooner", "Object failed to spawn.", ToastKind::Error);
            return;
        }
        ENTITY::FREEZE_ENTITY_POSITION(e, st_.spoonerFreezeNew ? TRUE : FALSE);
        spoonerPlaced_.push_back(e);
        spoonerSel_ = e;
        spoonerHolding_ = true;
        ui_.pushToast("Spooner Placed", label, ToastKind::Success);
    });
}

void WorldLife::spoonerSpawnPed(uint64_t key, const std::string& label) {
    jobs::post("Spooner Ped", [this, key, label]() {
        Vector3 base = st_.spoonerActive ? spoonerPos_ : CAM::GET_FINAL_RENDERED_CAM_COORD();
        Vector3 d = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
        Vector3 pos = game::vec(base.x + d.x * st_.spoonerDist, base.y + d.y * st_.spoonerDist, base.z + d.z * st_.spoonerDist);
        Ped p{};
        if (!game::createPedAt(key, pos, 0.0f, &p)) {
            ui_.pushToast("Spooner", "Ped failed to spawn.", ToastKind::Error);
            return;
        }
        ENTITY::FREEZE_ENTITY_POSITION(p, st_.spoonerFreezeNew ? TRUE : FALSE);
        spoonerPlaced_.push_back(p);
        spoonerSel_ = p;
        ui_.pushToast("Spooner Ped", label, ToastKind::Success);
    });
}

void WorldLife::spoonerSpawnVehicle(uint64_t key, const std::string& label) {
    jobs::post("Spooner Vehicle", [this, key, label]() {
        if (!game::loadModel(key, 4000)) return;
        Vector3 base = st_.spoonerActive ? spoonerPos_ : CAM::GET_FINAL_RENDERED_CAM_COORD();
        Vector3 d = game::rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
        Vector3 pos = game::vec(base.x + d.x * (st_.spoonerDist + 2.0f), base.y + d.y * (st_.spoonerDist + 2.0f), base.z + d.z * st_.spoonerDist);
        Vehicle v{};
        bool ok = spawnVehicle(key, pos, 0.0f, &v) && game::exists(v);
        game::releaseModel(key);
        if (!ok) return;
        ENTITY::FREEZE_ENTITY_POSITION(v, st_.spoonerFreezeNew ? TRUE : FALSE);
        spoonerPlaced_.push_back(v);
        spoonerSel_ = v;
        ui_.pushToast("Spooner Vehicle", label, ToastKind::Success);
    });
}

void WorldLife::spoonerCloneSelected() {
    if (!game::exists(spoonerSel_)) return;
    uint64_t k = game::modelOf(spoonerSel_);
    if (game::isVehicle(spoonerSel_)) spoonerSpawnVehicle(k, "Clone Vehicle");
    else if (game::isPed(spoonerSel_)) spoonerSpawnPed(k, "Clone Ped");
    else spoonerSpawnObject(k, "Clone Object");
}

void WorldLife::spoonerDropToGround() {
    if (!game::exists(spoonerSel_)) return;
    Vector3 c = game::coords(spoonerSel_);
    float gz = c.z;
    if (game::groundZ(c, &gz)) game::teleportImmediate(spoonerSel_, game::vec(c.x, c.y, gz + 0.05f));
}

void WorldLife::spoonerToggleFreeze() {
    if (!game::exists(spoonerSel_)) return;
    spoonerSelFrozen_ = !spoonerSelFrozen_;
    ENTITY::FREEZE_ENTITY_POSITION(spoonerSel_, spoonerSelFrozen_ ? TRUE : FALSE);
    ui_.pushToast("Spooner", spoonerSelFrozen_ ? "Frozen" : "Unfrozen", ToastKind::Info);
}

void WorldLife::spoonerToggleInvincible() {
    if (!game::exists(spoonerSel_)) return;
    spoonerSelInvinc_ = !spoonerSelInvinc_;
    ENTITY::SET_ENTITY_INVINCIBLE(spoonerSel_, spoonerSelInvinc_ ? TRUE : FALSE);
    ui_.pushToast("Spooner", spoonerSelInvinc_ ? "Invincible ON" : "Invincible OFF", ToastKind::Info);
}

void WorldLife::spoonerDeleteSelected() {
    if (!game::exists(spoonerSel_)) return;
    Entity e = spoonerSel_;
    game::deleteEntity(e);
    spoonerSel_ = Entity{};
    spoonerHolding_ = false;
}

void WorldLife::spoonerDeleteAllPlaced() {
    int n = 0;
    for (Entity& e : spoonerPlaced_) if (game::deleteEntity(e)) ++n;
    spoonerPlaced_.clear();
    spoonerSel_ = Entity{};
    spoonerHolding_ = false;
    ui_.pushToast("Spooner", "Deleted " + std::to_string(n) + " placed entity(s).", ToastKind::Info);
}

int WorldLife::spoonerPlacedCount() const {
    int c = 0;
    for (const Entity& e : spoonerPlaced_) if (game::exists(e)) ++c;
    return c;
}

std::string WorldLife::spoonerSelectedText() const {
    if (!game::exists(spoonerSel_)) return "None";
    if (game::isVehicle(spoonerSel_)) return "Vehicle";
    if (game::isPed(spoonerSel_)) return "Ped";
    return "Object";
}

// =========================================================================
// Tick & Render
// =========================================================================
void WorldLife::tick(float dt, double now, bool menuOpen) {
    Ped self = game::me();
    if (!game::exists(self)) return;
    updateGuards(self, now);
    updateSpooner(dt, menuOpen);
}

void WorldLife::render(bool cleanMode) {
    if (cleanMode) return;
    if (st_.npcMarker && game::exists(npcSel_)) {
        Vector3 c = game::coords(npcSel_);
        c.z += 1.05f;
        float sx = 0, sy = 0;
        if (game::worldToScreen(c, &sx, &sy) && sx >= 0.0f && sx <= 1.0f && sy >= 0.0f && sy <= 1.0f) {
            drawRect(sx - 0.005f, sy - 0.009f, 0.010f, 0.018f, cfg_.theme().accent);
            drawTextFont("NPC", sx, sy - 0.028f, 0.011f, cfg_.theme().accent2, 1, 2);
        }
    }
    if (st_.spoonerActive) {
        drawLine(0.494f, 0.5f, 0.506f, 0.5f, 0.0014f, cfg_.theme().accent2);
        drawLine(0.5f, 0.490f, 0.5f, 0.510f, 0.0014f, cfg_.theme().accent2);
        char b[96];
        std::snprintf(b, sizeof(b), "SPOONER  |  Sel: %s  |  Placed: %d  |  Dist: %.0fm",
                      spoonerSelectedText().c_str(), spoonerPlacedCount(), st_.spoonerDist);
        drawTextFont(b, 0.5f, 0.032f, 0.013f, cfg_.theme().textSelected, 1, 2);
    }
}

}  // namespace vf
