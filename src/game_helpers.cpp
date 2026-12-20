#include "game_helpers.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <utility>
#include "main.h"
#include "natives.h"

namespace vf::game {

namespace {
constexpr uint64_t kGetEntityModel = 0x6DEF2C9A2589560Cull;
constexpr uint64_t kIsModelValid = 0xF848F103C6D37271ull;
constexpr uint64_t kIsModelBoat = 0xA48BC4EA86630383ull;
constexpr uint64_t kIsModelPlane = 0x5C3921B17E2B61BBull;
constexpr uint64_t kIsModelHeli = 0xAE0D0E507B27B293ull;
constexpr uint64_t kIsModelBike = 0x6BFAB6E1A1886827ull;
constexpr uint64_t kRequestModel = 0x9DB903CF05D701C5ull;
constexpr uint64_t kHasModelLoaded = 0x622A2E49ED7C4747ull;
constexpr uint64_t kSetModelAsNoLongerNeeded = 0x45DA62A6DE7BB569ull;
constexpr uint64_t kChangePlayerPed = 0x0AB768C90340657Cull;
constexpr uint64_t kGetWaterHeightNoWaves = 0x5D9D3FC0230C96F5ull;
constexpr uint64_t kGetShapeTestResult = 0xAEF704E212175383ull;
constexpr uint64_t kGetPedNearbyPeds = 0x8173B594DC070A03ull;
constexpr uint64_t kGetPedNearbyVehicles = 0x05DEF27D30079634ull;
constexpr uint64_t kGetCurrentPedWeapon = 0x465FE2ABC5781BB4ull;
constexpr uint32_t kBuild1021Stamp = 1794606036u;
constexpr uint32_t kBuild1021Size = 0x0B06D000u;

// Verified GTA VI 1.0.2.1 skeleton RVAs (matches Kerosene metaped.cpp/bodyshape.cpp & IDA cf83d176fd4f)
constexpr uint32_t kResolvePedRva = 0x0526E340u;
constexpr uint32_t kBoneIndexRva = 0x000746E0u;
constexpr uint32_t kWorldPosRva = 0x04FB4F10u;

bool peekSafe(uintptr_t addr, void* out, size_t n) {
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(addr), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool skelSigOk(uintptr_t base, uint32_t rva, const uint8_t* expect, size_t n) {
    uint8_t cur[24] = {};
    return base && n <= sizeof(cur) && peekSafe(base + rva, cur, n) && std::memcmp(cur, expect, n) == 0;
}

bool skelApiReady(uintptr_t base) {
    static int state = 0;  // 0 unchecked, 1 ok, -1 unavailable
    if (state != 0) return state > 0;
    if (!base || !isBuild1021()) {
        state = -1;
        return false;
    }
    static const uint8_t kResSig[6] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8};
    static const uint8_t kIdxSig[16] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54,
                                        0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x38};
    static const uint8_t kPosSig[16] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x68, 0xC5, 0xF8,
                                        0x29, 0x74, 0x24, 0x50, 0x41, 0x83, 0xF8, 0xFF};
    bool ok = skelSigOk(base, kResolvePedRva, kResSig, sizeof(kResSig)) &&
              skelSigOk(base, kBoneIndexRva, kIdxSig, sizeof(kIdxSig)) &&
              skelSigOk(base, kWorldPosRva, kPosSig, sizeof(kPosSig));
    state = ok ? 1 : -1;
    if (ok) logLine("[Vicefart] Live 1.0.2.1 ped skeleton bone tracking enabled.");
    else logLine("[Vicefart] Ped skeleton signatures unavailable; using fallback aim offsets.");
    return ok;
}

uintptr_t resolvePedPtrRaw(uintptr_t base, uint64_t a, uint64_t b) {
    alignas(16) uint64_t ref[2] = {a, b};
    __try {
        return reinterpret_cast<uintptr_t(__fastcall*)(const void*)>(base + kResolvePedRva)(ref);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

uintptr_t callSkelGetterRaw(uintptr_t fn, uintptr_t pedPtr) {
    __try {
        return reinterpret_cast<uintptr_t(__fastcall*)(uintptr_t)>(fn)(pedPtr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

int boneIndexRaw(uintptr_t base, uintptr_t skel, uint32_t hash) {
    int ix = -1;
    __try {
        if (!reinterpret_cast<bool(__fastcall*)(uintptr_t, uint32_t, int*)>(base + kBoneIndexRva)(skel, hash, &ix)) {
            ix = -1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ix = -1;
    }
    return ix;
}

struct alignas(16) PodV4 { float x, y, z, w; };

bool boneWorldPosRaw(uintptr_t base, uintptr_t skel, int boneIdx, float outXYZ[3]) {
    if (boneIdx < 0) return false;
    PodV4 v{0.0f, 0.0f, 0.0f, 0.0f};
    __try {
        reinterpret_cast<void(__fastcall*)(uintptr_t, PodV4*, int)>(base + kWorldPosRva)(skel, &v, boneIdx);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return false;
    outXYZ[0] = v.x;
    outXYZ[1] = v.y;
    outXYZ[2] = v.z;
    return true;
}

int g_degVotes = 0;
int g_radVotes = 0;
int g_units = 0;  // 0 unknown (default degrees), 1 degrees, 2 radians

// Latch off failing worldGetAll pools (e.g. Vodka's peds pool read error) to eliminate log spam & frame spikes.
int g_pedPoolFail = 0;
int g_vehPoolFail = 0;
int g_objPoolFail = 0;
bool g_pedPoolBroken = false;
bool g_vehPoolBroken = false;
bool g_objPoolBroken = false;

bool readablePtr(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi{};
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000) {
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(mi.Protect & 0xEE)) {
            return false;
        }
    }
    return true;
}

template <typename Fill, typename Accept>
bool scanManagedArray(Fill fill, Accept accept) {
    alignas(16) uint64_t buf[8] = {};
    fill(reinterpret_cast<Any>(buf));
    uint64_t arr = buf[0];
    if (!readablePtr(arr, 0x30)) return false;
    const uint64_t* q = reinterpret_cast<const uint64_t*>(arr);
    uint64_t count = q[2];
    if (count > 512) return false;
    if (count == 0) return true;
    if (!readablePtr(arr + 0x28, size_t(count) * 16)) return false;
    for (uint64_t i = 0; i < count; ++i) {
        Entity e;
        e.a = q[5 + i * 2];
        e.b = q[6 + i * 2];
        if (e.valid()) accept(e);
    }
    return true;
}

struct EnumWinCtx { DWORD pid; HWND best; long area; };
BOOL CALLBACK findGameWinProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumWinCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid || !IsWindowVisible(hwnd)) return TRUE;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return TRUE;
    long w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w >= 640 && h >= 360 && w * h > ctx->area) {
        ctx->area = w * h;
        ctx->best = hwnd;
    }
    return TRUE;
}

inline bool bool8(uint64_t cell) { return (cell & 0xFF) != 0; }

Vector3 dirFrom(Vector3 rot, bool degrees) {
    const float k = degrees ? 0.01745329252f : 1.0f;
    float px = rot.x * k;
    float yz = rot.z * k;
    return vec(-std::sin(yz) * std::cos(px), std::cos(yz) * std::cos(px), std::sin(px));
}

float dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vector3 norm(Vector3 v) {
    float l = std::sqrt(dot(v, v));
    return l > 1e-5f ? vec(v.x / l, v.y / l, v.z / l) : vec(0.f, 1.f, 0.f);
}
}  // namespace

bool nativeOk(uint64_t nid) {
    static std::mutex mtx;
    static std::vector<std::pair<uint64_t, bool>> cache;
    std::lock_guard<std::mutex> lk(mtx);
    for (const auto& c : cache) {
        if (c.first == nid) return c.second;
    }
    bool ok = nativeExists(nid) != FALSE;
    cache.emplace_back(nid, ok);
    return ok;
}

Ped me() { return PLAYER::PLAYER_PED_ID(); }
int playerIndex() { return PLAYER::GET_PLAYER_INDEX(); }

Vehicle currentVehicle() {
    Ped p = me();
    if (!exists(p)) return Vehicle{};
    Vehicle v = PED::GET_VEHICLE_PED_IS_USING(p, FALSE);
    return exists(v) ? v : Vehicle{};
}

bool isDriver() {
    Ped p = me();
    if (!exists(p) || !PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE)) return false;
    Vehicle v = currentVehicle();
    return exists(v) && VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, -1) == p;
}

Entity mover() {
    Vehicle v = currentVehicle();
    return v.valid() ? Entity(v) : Entity(me());
}

bool exists(const Entity& e) { return e.valid() && ENTITY::DOES_ENTITY_EXIST(e); }
bool isPed(const Entity& e) { return exists(e) && ENTITY::IS_ENTITY_A_PED(e); }
bool isVehicle(const Entity& e) { return exists(e) && ENTITY::IS_ENTITY_A_VEHICLE(e); }
Vector3 coords(const Entity& e) { return ENTITY::GET_ENTITY_COORDS(e, FALSE); }

bool pedBonePos(const Ped& p, bool chest, Vector3* out) {
    if (!out || !p.valid()) return false;
    uintptr_t base = gameBase();
    if (!skelApiReady(base)) return false;

    uintptr_t pedPtr = resolvePedPtrRaw(base, p.a, p.b);
    if (pedPtr < 0x10000) return false;

    uintptr_t vt = 0, fn = 0;
    if (!peekSafe(pedPtr, &vt, sizeof(vt)) || vt < base || vt >= base + kBuild1021Size) return false;
    if (!peekSafe(vt + 0xA8, &fn, sizeof(fn)) || fn < base || fn >= base + kBuild1021Size) return false;

    uintptr_t skel = callSkelGetterRaw(fn, pedPtr);
    if (skel < 0x10000) return false;

    uintptr_t buf = 0;
    uint32_t parts = 0, n0 = 0, count = 0;
    int32_t n = 0;
    if (!peekSafe(skel, &buf, sizeof(buf)) ||
        !peekSafe(skel + 0x14, &parts, sizeof(parts)) ||
        !peekSafe(skel + 0x1D0, &n0, sizeof(n0)) ||
        !peekSafe(skel + 0x1D4, &count, sizeof(count)) ||
        !peekSafe(skel + 0x1D8, &n, sizeof(n))) {
        return false;
    }
    if (n <= 0 || n > 2048 || count == 0 || count > 4096 || parts == 0 || parts > 48 || n0 > count) {
        return false;
    }
    if (!readablePtr(buf, size_t(2 * n + 1) * 48 + size_t(count) * 4)) {
        return false;
    }

    static const uint32_t kHashEyeL = joaat("fb_l_eyeball");
    static const uint32_t kHashEyeR = joaat("fb_r_eyeball");
    static const uint32_t kHashHead = joaat("skel_head");
    static const uint32_t kHashNeck1 = joaat("skel_neck1");
    static const uint32_t kHashSpine3 = joaat("skel_spine3");
    static const uint32_t kHashSpine2 = joaat("skel_spine2");
    static const uint32_t kHashSpine4 = joaat("skel_spine4");
    static const uint32_t kHashSpine1 = joaat("skel_spine1");

    Vector3 got{};
    bool ok = false;

    if (!chest) {
        // 1. Midpoint between eyeballs tracks the face dead-on when leaning, crouching, or turning.
        int iEyeL = boneIndexRaw(base, skel, kHashEyeL);
        int iEyeR = boneIndexRaw(base, skel, kHashEyeR);
        float el[3] = {}, er[3] = {};
        if (iEyeL >= 0 && iEyeR >= 0 &&
            boneWorldPosRaw(base, skel, iEyeL, el) &&
            boneWorldPosRaw(base, skel, iEyeR, er)) {
            got = vec((el[0] + er[0]) * 0.5f, (el[1] + er[1]) * 0.5f, (el[2] + er[2]) * 0.5f);
            ok = true;
        } else {
            // 2. Fallback for LOD peds without facial rigs: skel_head lifted slightly along actual neck->head vector.
            int iHead = boneIndexRaw(base, skel, kHashHead);
            float hd[3] = {};
            if (iHead >= 0 && boneWorldPosRaw(base, skel, iHead, hd)) {
                got = vec(hd[0], hd[1], hd[2]);
                int iNeck = boneIndexRaw(base, skel, kHashNeck1);
                float nk[3] = {};
                if (iNeck >= 0 && boneWorldPosRaw(base, skel, iNeck, nk)) {
                    float ux = hd[0] - nk[0], uy = hd[1] - nk[1], uz = hd[2] - nk[2];
                    float ul = std::sqrt(ux * ux + uy * uy + uz * uz);
                    if (ul > 0.03f && ul < 0.45f) {
                        float lift = std::min(0.11f, ul * 0.42f);
                        got.x += (ux / ul) * lift;
                        got.y += (uy / ul) * lift;
                        got.z += (uz / ul) * lift;
                    }
                }
                ok = true;
            }
        }
    } else {
        const uint32_t chestOrder[5] = {kHashSpine3, kHashSpine2, kHashSpine4, kHashSpine1, kHashNeck1};
        for (uint32_t bh : chestOrder) {
            int bi = boneIndexRaw(base, skel, bh);
            float pos[3] = {};
            if (bi >= 0 && boneWorldPosRaw(base, skel, bi, pos)) {
                got = vec(pos[0], pos[1], pos[2]);
                ok = true;
                break;
            }
        }
    }

    if (!ok) return false;
    Vector3 origin = coords(p);
    if (dist(got, origin) > 2.2f) return false;
    *out = got;
    return true;
}

float heading(const Entity& e) { return ENTITY::GET_ENTITY_HEADING(e); }
Vector3 vec(float x, float y, float z) { return Vector3{x, y, z, 0.0f}; }

float dist(Vector3 a, Vector3 b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void teleportImmediate(const Entity& e, Vector3 p) {
    ENTITY::SET_ENTITY_COORDS(e, p, FALSE, FALSE, FALSE, FALSE, -1.0f);
}

bool deleteEntity(Entity& e) {
    if (!exists(e)) { e = Entity{}; return true; }
    if (e == me()) return false;
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
    Entity ref = e;
    if (ENTITY::IS_ENTITY_A_PED(ref)) {
        PED::DELETE_PED(reinterpret_cast<Any>(&ref));
    } else if (ENTITY::IS_ENTITY_A_VEHICLE(ref)) {
        VEHICLE::DELETE_VEHICLE(reinterpret_cast<Any>(&ref));
    } else {
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&ref));
    }
    if (ENTITY::DOES_ENTITY_EXIST(e)) {
        ref = e;
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&ref));
    }
    bool gone = !ENTITY::DOES_ENTITY_EXIST(e);
    if (gone) e = Entity{};
    return gone;
}

bool groundZ(Vector3 at, float* z) {
    alignas(16) float found[4] = {};
    alignas(16) float normal[4] = {};
    at.z = 1000.0f;
    if (!MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD(
            at, reinterpret_cast<Any>(found), reinterpret_cast<Any>(normal))) {
        return false;
    }
    *z = found[0];
    return std::isfinite(*z);
}

bool waterAt(float x, float y, float ground, float* out) {
    if (!nativeOk(kGetWaterHeightNoWaves)) return false;
    const float refs[] = {ground + 3.0f, std::max(ground, 0.0f) + 40.0f};
    for (float ref : refs) {
        alignas(16) float h[4] = {};
        if (!WATER::GET_WATER_HEIGHT_NO_WAVES(vec(x, y, ref), reinterpret_cast<Any>(h))) continue;
        float w = h[0];
        if (std::isfinite(w) && w > ground + 0.3f && w < ground + 80.0f && w > -20.0f && w < 300.0f) {
            *out = w;
            return true;
        }
    }
    return false;
}

bool aimHit(Vector3* at, Entity* hitEnt) {
    Vector3 from = CAM::GET_GAMEPLAY_CAM_COORD();
    Vector3 d = rotToDir(CAM::GET_GAMEPLAY_CAM_ROT(2));
    Vector3 to = vec(from.x + d.x * 1000.0f, from.y + d.y * 1000.0f, from.z + d.z * 1000.0f);
    int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, to, -1, me(), 7);
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
    uint32_t st = vh::invoke<uint32_t>(kGetShapeTestResult, h, hit, end, normal, ent, FALSE);
    if (st != 2 || !(hit[0] & 0xFF)) return false;
    std::memcpy(at, end, sizeof(Vector3));
    if (hitEnt) { hitEnt->a = ent[0]; hitEnt->b = ent[1]; }
    return true;
}

bool rotIsDegrees() { return g_units != 2; }

void learnRotationUnits() {
    if (g_units != 0 || !CAM::IS_GAMEPLAY_CAM_RENDERING()) return;
    Ped p = me();
    if (!exists(p)) return;
    Vector3 cam = CAM::GET_GAMEPLAY_CAM_COORD();
    Vector3 rot = CAM::GET_GAMEPLAY_CAM_ROT(2);
    Vector3 tgt = coords(p);
    tgt.z += 0.4f;
    Vector3 d = norm(vec(tgt.x - cam.x, tgt.y - cam.y, tgt.z - cam.z));
    float dd = dot(dirFrom(rot, true), d);
    float dr = dot(dirFrom(rot, false), d);
    if (std::fabs(dd - dr) < 0.4f) return;
    if (dd > 0.8f && dd > dr) ++g_degVotes;
    if (dr > 0.8f && dr > dd) ++g_radVotes;
    if (g_degVotes >= 12 && g_degVotes > g_radVotes * 4) {
        g_units = 1;
        logLine("[Vicefart] Camera rotations detected as degrees.");
    } else if (g_radVotes >= 12 && g_radVotes > g_degVotes * 4) {
        g_units = 2;
        logLine("[Vicefart] Camera rotations detected as radians.");
    }
}

Vector3 rotToDir(Vector3 rot) { return dirFrom(rot, rotIsDegrees()); }

uint64_t modelOf(const Entity& e) {
    return e.valid() ? vh::invoke<uint64_t>(kGetEntityModel, e) : 0;
}

bool modelIsBoat(uint64_t key) {
    return key && bool8(vh::invoke<uint64_t>(kIsModelBoat, key));
}

bool modelValid(uint64_t key) {
    return key && bool8(vh::invoke<uint64_t>(kIsModelValid, key));
}

bool loadModel(uint64_t key, int timeoutMs) {
    if (!key) return false;
    vh::invoke<void>(kRequestModel, key, FALSE);
    for (int waited = 0; waited < timeoutMs; waited += 50) {
        if (bool8(vh::invoke<uint64_t>(kHasModelLoaded, key))) return true;
        WAIT(50);
        vh::invoke<void>(kRequestModel, key, FALSE);
    }
    return bool8(vh::invoke<uint64_t>(kHasModelLoaded, key));
}

int losProbe(Vector3 from, Vector3 to, const Entity& ignore, Vector3* hitAt, Entity* hitEnt) {
    if (!nativeOk(kGetShapeTestResult)) return 0;
    int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(from, to, -1, ignore, 7);
    if (h <= 0) return 0;
    alignas(16) uint64_t hit[2] = {}, end[2] = {}, normal[2] = {}, ent[2] = {};
    uint32_t st = vh::invoke<uint32_t>(kGetShapeTestResult, h, hit, end, normal, ent, FALSE);
    if (st != 2) return 0;
    if (!(hit[0] & 0xFF)) return 1;
    if (hitAt) std::memcpy(hitAt, end, sizeof(Vector3));
    if (hitEnt) { hitEnt->a = ent[0]; hitEnt->b = ent[1]; }
    return 2;
}

float windowAspect() {
    static float cached = 16.0f / 9.0f;
    static DWORD lastMs = 0;
    static HWND cachedWnd = nullptr;
    DWORD now = GetTickCount();
    if (lastMs == 0 || now - lastMs > 1000) {
        lastMs = now;
        HWND w = cachedWnd;
        if (!w || !IsWindow(w) || !IsWindowVisible(w)) {
            HWND fg = GetForegroundWindow();
            DWORD fgPid = 0;
            if (fg) GetWindowThreadProcessId(fg, &fgPid);
            if (fg && fgPid == GetCurrentProcessId()) {
                w = fg;
            } else {
                EnumWinCtx ctx{GetCurrentProcessId(), nullptr, 0};
                EnumWindows(findGameWinProc, reinterpret_cast<LPARAM>(&ctx));
                w = ctx.best;
            }
            cachedWnd = w;
        }
        if (w) {
            RECT rc{};
            if (GetClientRect(w, &rc) && rc.bottom > rc.top && rc.right > rc.left) {
                float a = float(rc.right - rc.left) / float(rc.bottom - rc.top);
                if (a >= 0.8f && a <= 4.0f) cached = a;
            }
        }
    }
    return cached;
}

uint32_t heldWeapon(const Ped& p) {
    if (!exists(p) || !nativeOk(kGetCurrentPedWeapon)) return 0;
    alignas(16) uint64_t out[2] = {};
    vh::invoke<uint64_t>(kGetCurrentPedWeapon, p, out, 0, FALSE);
    return uint32_t(out[0]);
}

bool isWeaponGun(uint32_t w) {
    if (!w || w == 0x5595784Fu) return false;  // unarmed / nothing
    static std::mutex mtx;
    static std::vector<std::pair<uint32_t, bool>> cache;
    {
        std::lock_guard<std::mutex> lk(mtx);
        for (const auto& kv : cache) if (kv.first == w) return kv.second;
    }
    uint32_t g = WEAPON::GET_WEAPONTYPE_GROUP(w);
    bool gun = true;
    static const char* const kNonGun[] = {
        "GROUP_UNARMED", "GROUP_MELEE", "GROUP_THROWN",
        "GROUP_PETROLCAN", "GROUP_FIREEXTINGUISHER", "GROUP_PARACHUTE"
    };
    for (const char* ng : kNonGun) {
        if (g == joaat(ng)) { gun = false; break; }
    }
    {
        std::lock_guard<std::mutex> lk(mtx);
        if (cache.size() < 256) cache.emplace_back(w, gun);
    }
    return gun;
}

void fireBullet(Vector3 from, Vector3 to, int damage, uint32_t weapon, const Ped& owner) {
    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(from, to, damage, TRUE, weapon, owner, TRUE, 300.0f, FALSE);
}

bool isPoolBroken(int vhWorldKind) {
    if (vhWorldKind == VH_WORLD_PEDS) return g_pedPoolBroken;
    if (vhWorldKind == VH_WORLD_VEHICLES) return g_vehPoolBroken;
    if (vhWorldKind == VH_WORLD_OBJECTS) return g_objPoolBroken;
    return false;
}

std::vector<Ped> nearbyPeds(float radius, int maxCount) {
    std::vector<Ped> out;
    Ped self = me();
    if (!exists(self)) return out;
    Vector3 c = coords(self);
    std::vector<std::pair<float, Ped>> hits;

    auto acceptPed = [&](const Entity& e) {
        if (!exists(e) || e == self || !ENTITY::IS_ENTITY_A_PED(e) || PED::IS_PED_A_PLAYER(e)) return;
        for (const auto& h : hits) if (h.second == Ped(e)) return;
        float d = dist(coords(e), c);
        if (d <= radius) hits.emplace_back(d, Ped(e));
    };

    bool gotPool = false;
    if (!g_pedPoolBroken) {
        Entity buf[512] = {};
        int n = worldGetAll(VH_WORLD_PEDS, buf, 512);
        if (n > 0) {
            g_pedPoolFail = 0;
            gotPool = true;
            n = std::min(n, 512);
            hits.reserve(size_t(n));
            for (int i = 0; i < n; ++i) acceptPed(buf[i]);
        } else {
            if (++g_pedPoolFail >= 2) {
                g_pedPoolBroken = true;
                logLine("[Vicefart] worldGetAll peds pool unavailable; switched to GET_PED_NEARBY_PEDS managed array.");
            }
        }
    }

    // Primary fallback: GET_PED_NEARBY_PEDS managed array (no faulting GET_CLOSEST_PED).
    if (!gotPool && nativeOk(kGetPedNearbyPeds)) {
        scanManagedArray([&](Any buf) { PED::GET_PED_NEARBY_PEDS(self, buf, -1); }, acceptPed);
    }

    std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < hits.size() && int(out.size()) < maxCount; ++i) {
        out.push_back(hits[i].second);
    }
    return out;
}

std::vector<Ped> pedsNear(const Ped& who, int maxCount) {
    std::vector<Ped> out;
    if (!exists(who) || !nativeOk(kGetPedNearbyPeds)) return out;
    Ped self = me();
    scanManagedArray([&](Any buf) { PED::GET_PED_NEARBY_PEDS(who, buf, -1); }, [&](const Entity& e) {
        if (int(out.size()) >= maxCount || e == self || e == who) return;
        for (const Ped& o : out) if (o == Ped(e)) return;
        if (!exists(e) || !ENTITY::IS_ENTITY_A_PED(e) || PED::IS_PED_A_PLAYER(e)) return;
        out.push_back(Ped(e));
    });
    return out;
}

std::vector<Vehicle> nearbyVehicles(float radius, int maxCount) {
    std::vector<Vehicle> out;
    Ped self = me();
    if (!exists(self)) return out;
    Vector3 c = coords(self);
    Vehicle mine = currentVehicle();
    std::vector<std::pair<float, Vehicle>> hits;

    auto acceptVeh = [&](const Entity& e) {
        if (!exists(e) || e == mine || !ENTITY::IS_ENTITY_A_VEHICLE(e)) return;
        for (const auto& h : hits) if (h.second == Vehicle(e)) return;
        float d = dist(coords(e), c);
        if (d <= radius) hits.emplace_back(d, Vehicle(e));
    };

    bool gotPool = false;
    if (!g_vehPoolBroken) {
        Entity buf[512] = {};
        int n = worldGetAll(VH_WORLD_VEHICLES, buf, 512);
        if (n > 0) {
            g_vehPoolFail = 0;
            gotPool = true;
            n = std::min(n, 512);
            hits.reserve(size_t(n));
            for (int i = 0; i < n; ++i) acceptVeh(buf[i]);
        } else if (++g_vehPoolFail >= 3) {
            g_vehPoolBroken = true;
            logLine("[Vicefart] worldGetAll vehicles pool unavailable; switched to GET_PED_NEARBY_VEHICLES.");
        }
    }

    if (!gotPool && nativeOk(kGetPedNearbyVehicles)) {
        scanManagedArray([&](Any buf) { PED::GET_PED_NEARBY_VEHICLES(self, buf); }, acceptVeh);
    }

    std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < hits.size() && int(out.size()) < maxCount; ++i) {
        out.push_back(hits[i].second);
    }
    return out;
}

std::vector<Vehicle> vehiclesNear(const Ped& who, int maxCount) {
    std::vector<Vehicle> out;
    if (!exists(who) || !nativeOk(kGetPedNearbyVehicles)) return out;
    Vehicle mine = currentVehicle();
    scanManagedArray([&](Any buf) { PED::GET_PED_NEARBY_VEHICLES(who, buf); }, [&](const Entity& e) {
        if (int(out.size()) >= maxCount || e == mine) return;
        for (const Vehicle& o : out) if (o == Vehicle(e)) return;
        if (!exists(e) || !ENTITY::IS_ENTITY_A_VEHICLE(e)) return;
        out.push_back(Vehicle(e));
    });
    return out;
}

bool changePlayerPed(const Ped& target, bool fresh) {
    if (!exists(target)) return false;
    vh::invoke<uint64_t>(kChangePlayerPed, playerIndex(), target, fresh ? TRUE : FALSE, FALSE, FALSE);
    for (int i = 0; i < 30; ++i) {
        if (me() == target) return true;
        WAIT(50);
    }
    return me() == target;
}

Ped aimedPed() {
    Entity hit{};
    if (PLAYER::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(playerIndex(), reinterpret_cast<Any>(&hit)) && isPed(hit)) {
        if (Ped(hit) != me()) return Ped(hit);
    }
    Vector3 at{};
    Entity ray{};
    if (aimHit(&at, &ray) && isPed(ray) && Ped(ray) != me()) {
        return Ped(ray);
    }
    // Narrow cone fallback around camera forward ray
    Vector3 cam = CAM::GET_FINAL_RENDERED_CAM_COORD();
    Vector3 dir = rotToDir(CAM::GET_FINAL_RENDERED_CAM_ROT(2));
    Ped best{};
    float bestScore = 0.992f;
    for (const Ped& p : nearbyPeds(90.0f, 48)) {
        Vector3 c = coords(p);
        c.z += 0.35f;
        Vector3 d = norm(vec(c.x - cam.x, c.y - cam.y, c.z - cam.z));
        float cs = dot(d, dir);
        if (cs > bestScore) { bestScore = cs; best = p; }
    }
    return best;
}

bool worldToScreen(Vector3 p, float* sx, float* sy) {
    alignas(16) float ox[4] = {};
    alignas(16) float oy[4] = {};
    if (GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(p, reinterpret_cast<Any>(ox), reinterpret_cast<Any>(oy))) {
        if (std::isfinite(ox[0]) && std::isfinite(oy[0])) {
            *sx = ox[0];
            *sy = oy[0];
            return true;
        }
    }
    return false;
}

bool modelIsPlane(uint64_t key) {
    return key && nativeOk(kIsModelPlane) && bool8(vh::invoke<uint64_t>(kIsModelPlane, key));
}

bool modelIsHeli(uint64_t key) {
    return key && nativeOk(kIsModelHeli) && bool8(vh::invoke<uint64_t>(kIsModelHeli, key));
}

bool modelIsBike(uint64_t key) {
    return key && nativeOk(kIsModelBike) && bool8(vh::invoke<uint64_t>(kIsModelBike, key));
}

bool roadVehicle(const Vehicle& v) {
    if (!exists(v)) return false;
    uint64_t k = modelOf(v);
    if (!k) return true;
    if (modelIsBoat(k) || modelIsPlane(k) || modelIsHeli(k)) return false;
    return true;
}

void releaseModel(uint64_t key) {
    if (key && nativeOk(kSetModelAsNoLongerNeeded)) {
        vh::invoke<void>(kSetModelAsNoLongerNeeded, key);
    }
}

uint32_t joaat(const char* s) {
    uint32_t h = 0;
    if (!s) return 0;
    for (; *s; ++s) {
        unsigned char c = static_cast<unsigned char>(*s);
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c + 32);
        h += c;
        h += (h << 10);
        h ^= (h >> 6);
    }
    h += (h << 3);
    h ^= (h >> 11);
    h += (h << 15);
    return h;
}

bool createPedAt(uint64_t key, Vector3 pos, float headingRad, Ped* out) {
    if (!key || !out) return false;
    if (!loadModel(key, 5000)) return false;
    Ped p{};
    bool ok = spawnPed(key, pos, headingRad, &p) && exists(p);
    releaseModel(key);
    if (!ok) return false;
    *out = p;
    return true;
}

bool createObjectAt(uint64_t key, Vector3 pos, bool /*dynamicObj*/, Entity* out) {
    if (!key || !out) return false;
    if (!loadModel(key, 5000)) return false;
    Object obj{};
    bool ok = spawnObject(key, pos, &obj) && exists(obj);
    releaseModel(key);
    if (!ok) return false;
    *out = obj;
    return true;
}

std::vector<Entity> nearbyObjects(float radius, int maxCount) {
    std::vector<Entity> out;
    if (g_objPoolBroken) return out;
    Ped self = me();
    if (!exists(self)) return out;
    Vector3 c = coords(self);
    Entity buf[512] = {};
    int n = worldGetAll(VH_WORLD_OBJECTS, buf, 512);
    if (n <= 0) {
        if (++g_objPoolFail >= 3) {
            g_objPoolBroken = true;
            logLine("[Vicefart] worldGetAll objects pool unavailable; latched off.");
        }
        return out;
    }
    g_objPoolFail = 0;
    n = std::min(n, 512);
    std::vector<std::pair<float, Entity>> hits;
    hits.reserve(size_t(n));
    for (int i = 0; i < n; ++i) {
        Entity o = buf[i];
        if (!exists(o)) continue;
        float d = dist(coords(o), c);
        if (d <= radius) hits.emplace_back(d, o);
    }
    std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < hits.size() && int(out.size()) < maxCount; ++i) {
        out.push_back(hits[i].second);
    }
    return out;
}

uintptr_t gameBase() {
    static uintptr_t cached = 0;
    if (!cached) cached = reinterpret_cast<uintptr_t>(getGameBase());
    return cached;
}

bool readPEBuild(uintptr_t base, uint32_t* stamp, uint32_t* imageSize) {
    if (!base) return false;
    __try {
        const auto* dos = reinterpret_cast<const uint8_t*>(base);
        if (dos[0] != 'M' || dos[1] != 'Z') return false;
        uint32_t pe = 0;
        std::memcpy(&pe, dos + 0x3C, 4);
        if (pe < 0x40 || pe > 0x1000) return false;
        uint32_t sig = 0;
        std::memcpy(&sig, dos + pe, 4);
        if (sig != 0x00004550u) return false;
        if (stamp) std::memcpy(stamp, dos + pe + 8, 4);
        if (imageSize) std::memcpy(imageSize, dos + pe + 0x18 + 0x38, 4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool isBuild1021() {
    static int state = 0;
    if (state != 0) return state > 0;
    uint32_t stamp = 0, sz = 0;
    if (readPEBuild(gameBase(), &stamp, &sz) && stamp == kBuild1021Stamp && sz == kBuild1021Size) {
        state = 1;
    } else {
        state = -1;
    }
    return state > 0;
}

}  // namespace vf::game
