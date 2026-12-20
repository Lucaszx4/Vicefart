#include "wardrobe_and_body.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <windows.h>
#include "game_helpers.h"
#include "jobs.h"
#include "main.h"
#include "natives.h"

namespace vf {

namespace {

// Struct layout matching verbatim Kerosene wardrobe_catalog.inc (6,311 items, 43 categories)
struct CatCategory { const char* name; int group; const char* male; const char* female; };
struct CatItem { uint32_t id; uint16_t cat; uint16_t name, variant; uint8_t gender, flags; uint16_t parts; };
struct ExtraItem { uint32_t item, pack; int16_t cat; uint16_t name, variant; uint8_t gender, kind; };
struct ThemeItem { uint32_t item, pack; uint8_t theme, extra; };
struct KitAlt { uint32_t item, pack, alt; };
struct KitPin { uint32_t item; uint64_t model; };
struct KitWith { uint32_t item, pack, with, withPack; };
#include "wardrobe_catalog.inc"

constexpr int kCatCount = int(sizeof(kCats) / sizeof(kCats[0]));
constexpr int kItemCount = int(sizeof(kItems) / sizeof(kItems[0]));

// MetaPed 1.0.2.1 RVAs & natives (from Kerosene metaped.cpp, MIT)
constexpr uint64_t kWearNative = 0x33E80177B03DA5B6ull;
constexpr uint64_t kTakeOffNative = 0xD91AA37E72B91618ull;
constexpr uint64_t kResolveRva = 0x0526E340u, kMetaRva = 0x00FE83B0u, kRemoveRva = 0x027AB720u;
constexpr uint64_t kNewInvRva = 0x01AD8D40u, kAttachRva = 0x01AD8A60u, kFillRva = 0x02772770u, kBuildRva = 0x027993D0u;
constexpr uint64_t kBuiltRva = 0x0384FD20u, kCopy20Rva = 0x02FA9450u, kFailedRva = 0x02799220u, kCopy4Rva = 0x013B41F0u;
constexpr uint64_t kNopRva = 0x00004380u, kPedPoolRva = 0x0ABB6918u;
constexpr uint64_t kKeyRva = 0x01A67930u, kResidentRva = 0x019E4DD0u, kRequestRva = 0x007A0E80u;
constexpr uint32_t kModelInfoOff = 0x20, kGenderOff = 0x264, kGenderOther = 0xF6A70676u;

struct Slice { const uint32_t* categories; uint32_t count; uint32_t reserved; };
struct Delegate { const void* ctx; uint64_t invoke, copy, destroy; };
#pragma pack(push, 4)
struct BuiltCtx { uint32_t pedHandle, inv; uint8_t flag, pad[3]; uint32_t ref[2]; };
#pragma pack(pop)

// Categories safe to strip (leaves body layers basetops/basebottoms/bodyuppers/bodylowers intact)
const uint32_t kStripCats[] = {
    0x768BC00Au, 0x3E3E663Eu, 0xA997270Cu, 0x05028601u, 0xB26E035Du, 0x1FA32872u,
    0x1B3E549Cu, 0xD0C4E8D3u, 0xB7174333u, 0x2530336Du, 0x3F50F104u, 0xCDC8E407u,
    0x690FFEE0u, 0x2CAA4535u, 0x70D4BE6Au, 0x0818A780u, 0xB82D0DBAu, 0xAD664D61u,
    0xE06D30CEu, 0xECE2D351u, 0x485EE834u, 0x52B16A2Eu, 0xAC641C9Au, 0x69BE105Fu,
    0xE067789Fu, 0xF6DA9DB6u, 0x596DBAB8u, 0xF6D4976Du, 0x1D4C528Au, 0xC9A23663u,
    0x917311A8u, 0x49C12CE0u, 0xA0E3AB7Fu, 0xDAB87ACEu, 0xD7C6BADDu, 0xC694E875u,
    0x777EC6EFu, 0x2393DFC8u, 0x7B420F92u, 0xEABE0032u, 0xF8BB65BEu, 0x23858DCEu,
    0x8E88BCDEu, 0x9925C067u, 0x119F1244u, 0x7505EF42u, 0xD49A5421u, 0x7A4CDFC3u,
    0xBCC9A791u, 0xCDD4AEB5u, 0x83258230u, 0xB8F8D0AEu, 0x5FC29285u, 0x284F1925u,
    0x7939AA29u, 0xE42FA6F7u, 0x7FE84E9Eu, 0xA0D27180u, 0x8D150D40u, 0xB57E3AA1u,
};

// Body Shape 1.0.2.1 RVAs (from Kerosene bodyshape.cpp, MIT; method KLVS & Z-ROX / Modmee)
constexpr uint32_t kBsEntityFromId = 0x04D9FA40u, kBsSetParam = 0x04F95310u;
constexpr uint32_t kBsType1 = 0x099A9FE8u, kBsType2 = 0x0A95DF30u, kBsType3 = 0x0ABC3B18u;
constexpr uint32_t kBsBodyDof = 0x2DEEFADDu;

bool peekSafe(uintptr_t a, void* out, size_t n) {
    __try { std::memcpy(out, reinterpret_cast<const void*>(a), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool writeFloatSafe(uintptr_t a, float v) {
    __try { *reinterpret_cast<volatile float*>(a) = v; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string itemLabel(const CatItem& it) {
    std::string s = kStr[it.name];
    if (it.variant) {
        std::string v = kStr[it.variant];
        if (!v.empty()) s += " (" + v + ")";
    }
    if (s.empty()) {
        char b[24]; std::snprintf(b, sizeof(b), "Piece %08X", it.id);
        s = b;
    }
    return s;
}

uint64_t resolvePedPtr(uintptr_t base, const Ped& p) {
    alignas(16) uint64_t ref[2] = {p.a, p.b};
    __try { return reinterpret_cast<uint64_t(__fastcall*)(const void*)>(base + kResolveRva)(ref); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

uint64_t getMetaObj(uintptr_t base, uint32_t ecs) {
    __try { return reinterpret_cast<uint64_t(__fastcall*)(uint32_t)>(base + kMetaRva)(ecs); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

bool stripCatsSafe(uintptr_t base, uint64_t pedPtr) {
    Slice sl{kStripCats, uint32_t(sizeof(kStripCats) / sizeof(kStripCats[0])), 0};
    __try {
        reinterpret_cast<void(__fastcall*)(uint64_t, const Slice*, void*, uint8_t)>(base + kRemoveRva)(pedPtr, &sl, nullptr, 0x1D);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool buildKeySafe(uintptr_t base, uint64_t pedPtr, uint32_t item, uint32_t pack, uint8_t outKey[12]) {
    __try {
        uint64_t info = *reinterpret_cast<const uint64_t*>(pedPtr + kModelInfoOff);
        uint32_t gender = 0;
        if (info) {
            uint32_t raw = *reinterpret_cast<const uint32_t*>(info + kGenderOff);
            gender = (raw != 0 && raw != kGenderOther) ? 1u : 0u;
        }
        std::memset(outKey, 0, 12);
        reinterpret_cast<uint8_t*(__fastcall*)(uint8_t*, uint32_t, uint32_t, uint32_t)>(base + kKeyRva)(outKey, item, gender, pack);
        outKey[10] = 0x0F;  // every LOD
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool isKeyResident(uintptr_t base, const uint8_t key[12]) {
    __try { return reinterpret_cast<uint8_t(__fastcall*)(const uint8_t*)>(base + kResidentRva)(key) != 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool requestKey(uintptr_t base, const uint8_t key[12], Vector3 pos) {
    alignas(16) float p4[4] = {pos.x, pos.y, pos.z, 0.0f};
    uint8_t out[12] = {};
    Delegate empty{};
    __try {
        reinterpret_cast<void*(__fastcall*)(uint8_t*, const uint8_t*, uint32_t, const float*, const Delegate*, const Delegate*)>(base + kRequestRva)(
            out, key, 0, p4, &empty, &empty);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool isStripCategory(uint32_t cat) {
    for (uint32_t c : kStripCats) if (c == cat) return true;
    return false;
}

struct RawWornRec {
    uint32_t item;
    uint32_t category;
    uint64_t keyLo;
    uint32_t keyHi;
    uint8_t hasKey;
};

bool readWornRawSafe(uintptr_t base, uint64_t pedPtr, RawWornRec* out, uint32_t maxOut, uint32_t* outCount) {
    *outCount = 0;
    __try {
        uint32_t ecs = *reinterpret_cast<const uint32_t*>(pedPtr + 0x9C);
        if (!ecs) return false;
        uint64_t meta = reinterpret_cast<uint64_t(__fastcall*)(uint32_t)>(base + kMetaRva)(ecs);
        if (!meta) return false;
        uint32_t cnt = *reinterpret_cast<const uint32_t*>(meta + 0x160);
        if (cnt > 256) return false;
        uint32_t written = 0;
        for (uint32_t i = 0; i < cnt && written < maxOut; ++i) {
            uint64_t blk = *reinterpret_cast<const uint64_t*>(meta + 0x168 + (i / 3) * 8);
            if (!blk) continue;
            uint64_t entry = blk + (i % 3) * 0x28;
            uint64_t def = *reinterpret_cast<const uint64_t*>(entry);
            if (!def) continue;
            uint32_t item = *reinterpret_cast<const uint32_t*>(def + 0x50);
            uint32_t cat = *reinterpret_cast<const uint32_t*>(def + 0x54);
            if (!item) continue;
            RawWornRec& w = out[written++];
            w.item = item;
            w.category = cat;
            w.keyLo = 0;
            w.keyHi = 0;
            w.hasKey = 0;
            uint64_t rec = *reinterpret_cast<const uint64_t*>(entry + 0x08);
            if (rec > 0x10000) {
                for (uint32_t o = 0; o <= 0x20; o += 4) {
                    const uint8_t* k = reinterpret_cast<const uint8_t*>(rec + o);
                    uint32_t ki = 0;
                    std::memcpy(&ki, k, 4);
                    if (ki == item && k[11] == 0xFF) {
                        std::memcpy(&w.keyLo, k, 8);
                        std::memcpy(&w.keyHi, k + 8, 4);
                        w.hasKey = (w.keyLo != 0) ? 1 : 0;
                        break;
                    }
                }
            }
        }
        *outCount = written;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool rebuildPedLookSafe(uintptr_t base, uint64_t pedPtr, const Ped& pedRef) {
    __try {
        uint64_t pool = *reinterpret_cast<const uint64_t*>(base + kPedPoolRva);
        if (!pool) return false;
        uint64_t pbase = *reinterpret_cast<const uint64_t*>(pool);
        uint32_t psize = *reinterpret_cast<const uint32_t*>(pool + 8);
        uint64_t pflags = *reinterpret_cast<const uint64_t*>(pool + 0x28);
        if (!pbase || !psize || !pflags || pedPtr < pbase) return false;
        uint32_t idx = uint32_t((pedPtr - pbase) / psize) & 0x1FFFFu;
        uint32_t handle = (*reinterpret_cast<const uint32_t*>(pflags + uint64_t(idx) * 4) & 0xFFFE0000u) | idx;

        // Prefer GTA VI's outfit-collection copy rebuild (0xF3C87E2F9F2FF6B1) so body occlusion matches worn pieces.
        uint32_t inv = 0xFFFFFFFFu;
        bool usedCollection = false;
        if (game::nativeOk(0xF3C87E2F9F2FF6B1ull) && game::nativeOk(0x01905CE10F8F2159ull) && game::nativeOk(0x8D7FC24751107432ull)) {
            uint32_t col = uint32_t(vh::invoke<int>(0xF3C87E2F9F2FF6B1ull));
            if (col && (col & 0xFFFF) != 0xFFFF) {
                if (vh::invoke<BOOL>(0x01905CE10F8F2159ull, pedRef, int(col))) {
                    inv = col;
                    usedCollection = true;
                } else {
                    vh::invoke<void>(0x8D7FC24751107432ull, int(col));
                }
            }
        }
        if (!usedCollection) {
            uint8_t created = 0;
            reinterpret_cast<uint64_t(__fastcall*)(uint32_t*, uint8_t*, uint8_t)>(base + kNewInvRva)(&inv, &created, 2);
            if ((inv & 0xFFFF) == 0xFFFF) return false;
        }
        if (!reinterpret_cast<uint8_t(__fastcall*)(uint64_t, uint32_t)>(base + kAttachRva)(pedPtr, inv)) {
            if (usedCollection) vh::invoke<void>(0x8D7FC24751107432ull, int(inv));
            return false;
        }
        if (!usedCollection) {
            reinterpret_cast<uint64_t(__fastcall*)(uint32_t, uint64_t, const uint32_t*, uint64_t, uint64_t, uint32_t)>(base + kFillRva)(inv, pedPtr, nullptr, 0, 0, 0);
        }
        BuiltCtx built{handle, inv, 0, {0, 0}, {0, 0}};
        uint32_t failedCtx = inv;
        Delegate onBuilt{&built, base + kBuiltRva, base + kCopy20Rva, base + kNopRva};
        Delegate onFailed{&failedCtx, base + kFailedRva, base + kCopy4Rva, base + kNopRva};
        return reinterpret_cast<uint8_t(__fastcall*)(uint32_t, uint8_t, const Delegate*, const Delegate*)>(base + kBuildRva)(inv, 1, &onBuilt, &onFailed) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool callSetParam(uintptr_t base, uintptr_t store, uint32_t id, float val) {
    __try {
        reinterpret_cast<void(__fastcall*)(uintptr_t, uint32_t, float)>(base + kBsSetParam)(store, id, val);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool setPedScaleSafe(uintptr_t pedPtr, float want) {
    __try {
        float w = want - 1.0f;
        writeFloatSafe(pedPtr + 0x40 + 0x1C, w);
        writeFloatSafe(pedPtr + 0x40 + 0x2C, w);
        uintptr_t p28 = *reinterpret_cast<const uintptr_t*>(pedPtr + 0x28);
        if (p28 > 0x10000) {
            writeFloatSafe(p28 + 0x160 + 0x1C, w);
            writeFloatSafe(p28 + 0x160 + 0x2C, w);
            writeFloatSafe(p28 + 0x1E0 + 0x1C, w);
            writeFloatSafe(p28 + 0x1E0 + 0x2C, w);
        }
        uintptr_t p38 = *reinterpret_cast<const uintptr_t*>(pedPtr + 0x38);
        if (p38 > 0x10000) {
            writeFloatSafe(p38 + 0x50 + 0x1C, w);
            writeFloatSafe(p38 + 0x50 + 0x2C, w);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uintptr_t findBodyStore(uintptr_t base, uintptr_t pedPtr) {
    __try {
        uint32_t ecs = *reinterpret_cast<const uint32_t*>(pedPtr + 0x9C);
        uintptr_t ent = reinterpret_cast<uintptr_t(__fastcall*)(uint32_t)>(base + kBsEntityFromId)(ecs);
        if (!ent) return 0;
        // Walk component pointer slots referenced by the three type indices
        uint32_t t1 = *reinterpret_cast<const uint32_t*>(base + kBsType1);
        uint32_t t2 = *reinterpret_cast<const uint32_t*>(base + kBsType2);
        uint32_t t3 = *reinterpret_cast<const uint32_t*>(base + kBsType3);
        (void)t1; (void)t2; (void)t3;
        // Scan entity's first 64 pointer slots for a param store whose +0x20/+0x50 holds body DOFs
        for (size_t off = 0x10; off < 0x200; off += 8) {
            uintptr_t cand = *reinterpret_cast<const uintptr_t*>(ent + off);
            if (cand < 0x10000 || cand > 0x7FFFFFFFFFFFull || (cand & 7)) continue;
            uint32_t cnt = 0; uintptr_t list = 0;
            if (!peekSafe(cand + 0x50, &cnt, 4) || !peekSafe(cand + 0x20, &list, 8)) continue;
            if (cnt == 0 || cnt > 2048 || list < 0x10000) continue;
            for (uint32_t i = 0; i < std::min<uint32_t>(cnt, 16); ++i) {
                uint32_t dofType = 0;
                if (peekSafe(list + size_t(i) * 12 + 4, &dofType, 4) && dofType == kBsBodyDof) return cand;
            }
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

}  // namespace

WardrobeAndBody::WardrobeAndBody(ConfigManager& cfg, UiRenderer& ui) : cfg_(cfg), ui_(ui) {}

void WardrobeAndBody::init() {
    loadOutfits();
    loadStripSnapshot();
}

const std::vector<std::string>& WardrobeAndBody::bodyGroupNames() {
    static const std::vector<std::string> v = {"Chest", "Belly & Waist", "Hips & Butt", "Legs", "Arms & Shoulders", "Back & Neck"};
    return v;
}

const std::vector<BodySliderInfo>& WardrobeAndBody::bodySliders() {
    static const std::vector<BodySliderInfo> v = {
        {"chest_fat", "Chest Fat", 0, 0xFBC18785u, 0x47164EB7u},
        {"chest_muscle", "Chest Muscle", 0, 0xF8CA1901u, 0},
        {"breast_size", "Breast Size", 0, 0x377B0101u, 0x48F90678u},
        {"breast_height", "Breast Height", 0, 0xF9BC636Eu, 0x12B6DD5Fu},
        {"breast_spacing", "Breast Spacing", 0, 0xB3E7142Fu, 0x36C800C8u},
        {"breast_round", "Breast Roundness", 0, 0x8A7D0C78u, 0xB2EFCB7Fu},
        {"cleavage", "Cleavage", 0, 0xF9DC7B4Cu, 0xC7717EDFu},
        {"chest_height", "Chest Height", 0, 0xA064C82Bu, 0x9B89A2B0u},
        {"belly_fat", "Belly Fat", 1, 0xEFC858C0u, 0x74A5940Eu},
        {"belly_muscle", "Belly Muscle", 1, 0x860A629Au, 0},
        {"belly_round", "Belly Roundness", 1, 0xA1AEDE2Au, 0},
        {"love_handles", "Love Handles", 1, 0xB0C81E7Fu, 0x9FFEC641u},
        {"love_handles_muscle", "Love Handles Muscle", 1, 0x3F088CD7u, 0},
        {"hip_fat", "Hip Fat", 2, 0x0978BF99u, 0x596B89F1u},
        {"hip_muscle", "Hip Muscle", 2, 0xFC1AAED3u, 0},
        {"hip_width", "Hip Width", 2, 0x6C83D62Bu, 0},
        {"hip_height", "Hip Height", 2, 0xA64A2B22u, 0xEE16A69Cu},
        {"butt_fat", "Butt Fat", 2, 0xB65F7951u, 0x1D70BFC2u},
        {"butt_muscle", "Butt Muscle", 2, 0x2267FEEBu, 0},
        {"butt_size", "Butt Size", 2, 0x5A502AE2u, 0},
        {"thigh_fat", "Thigh Fat", 3, 0x525A6395u, 0x7636CA63u},
        {"thigh_muscle", "Thigh Muscle", 3, 0x9E37DC2Eu, 0},
        {"calf_fat", "Calf Fat", 3, 0x4C92B04Au, 0xB3925C52u},
        {"calf_muscle", "Calf Muscle", 3, 0x798AA11Fu, 0},
        {"shoulder_fat", "Shoulder Fat", 4, 0x6D8264CAu, 0xFB039566u},
        {"shoulder_muscle", "Shoulder Muscle", 4, 0xAB82DA7Bu, 0},
        {"upper_arm_fat", "Upper Arm Fat", 4, 0xC8A41369u, 0x5A7029E5u},
        {"upper_arm_muscle", "Upper Arm Muscle", 4, 0x37657A6Bu, 0},
        {"biceps", "Biceps", 4, 0xC0FD5915u, 0},
        {"triceps", "Triceps", 4, 0xA981E727u, 0},
        {"forearm_fat", "Forearm Fat", 4, 0x7E5F130Bu, 0x49C5AC98u},
        {"forearm_muscle", "Forearm Muscle", 4, 0x33C4E1EAu, 0},
        {"back_fat", "Back Fat", 5, 0x722B3991u, 0xE79422CFu},
        {"back_muscle", "Back Muscle", 5, 0x083E8443u, 0},
        {"neck_fat", "Neck Fat", 5, 0x334633C1u, 0xEFC4DBFFu},
        {"neck_muscle", "Neck Muscle", 5, 0x97D111CFu, 0},
    };
    return v;
}

std::vector<WardrobeCatInfo> WardrobeAndBody::categories(int group) {
    std::vector<WardrobeCatInfo> out;
    for (int c = 0; c < kCatCount; ++c) {
        if (kCats[c].group != group) continue;
        int cnt = 0;
        for (int i = 0; i < kItemCount; ++i) if (kItems[i].cat == c) ++cnt;
        if (cnt > 0) out.push_back({c, kCats[c].male, group, cnt});
    }
    return out;
}

std::vector<WardrobeItemInfo> WardrobeAndBody::itemsInCategory(int cat, int maxOut) {
    std::vector<WardrobeItemInfo> out;
    for (int i = 0; i < kItemCount && int(out.size()) < maxOut; ++i) {
        if (kItems[i].cat == cat) out.push_back({kItems[i].id, itemLabel(kItems[i]), cat, kItems[i].gender});
    }
    return out;
}

std::vector<WardrobeItemInfo> WardrobeAndBody::searchItems(const std::string& q, int maxOut) {
    std::vector<WardrobeItemInfo> out;
    std::string ql = toLower(q);
    for (int i = 0; i < kItemCount && int(out.size()) < maxOut; ++i) {
        std::string lbl = itemLabel(kItems[i]);
        if (ql.empty() || toLower(lbl).find(ql) != std::string::npos ||
            toLower(kCats[kItems[i].cat].male).find(ql) != std::string::npos) {
            out.push_back({kItems[i].id, lbl, kItems[i].cat, kItems[i].gender});
        }
    }
    return out;
}

bool WardrobeAndBody::metapedCheck() {
    if (metaFaulted_) return false;
    if (metaState_ != 0) return metaState_ > 0;
    if (!game::isBuild1021()) { metaState_ = -1; return false; }
    uintptr_t b = game::gameBase();
    uint8_t s1[6] = {}, s2[12] = {};
    if (!peekSafe(b + kResolveRva, s1, 6) || !peekSafe(b + kMetaRva, s2, 12)) { metaState_ = -1; return false; }
    const uint8_t e1[6] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8};
    const uint8_t e2[12] = {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x06, 0x00};
    metaState_ = (std::memcmp(s1, e1, 6) == 0 && std::memcmp(s2, e2, 12) == 0) ? 1 : -1;
    return metaState_ > 0;
}

bool WardrobeAndBody::bodyCheck() {
    if (bodyState_ != 0) return bodyState_ > 0;
    if (!game::isBuild1021()) { bodyState_ = -1; return false; }
    uintptr_t b = game::gameBase();
    uint8_t s1[8] = {}, s2[8] = {};
    const uint8_t e1[8] = {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00};
    const uint8_t e2[8] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54};
    bodyState_ = (peekSafe(b + kBsEntityFromId, s1, 8) && peekSafe(b + kBsSetParam, s2, 8) &&
                  std::memcmp(s1, e1, 8) == 0 && std::memcmp(s2, e2, 8) == 0) ? 1 : -1;
    return bodyState_ > 0;
}

std::string WardrobeAndBody::statusText() const {
    if (metaFaulted_) return "Disabled (fault)";
    return game::isBuild1021() ? "1.0.2.1 Live MetaPed" : "N/A (1.0.2.1 only)";
}

std::string WardrobeAndBody::bodyShapeStatus() const {
    return game::isBuild1021() ? "1.0.2.1 Ready" : "N/A (1.0.2.1 only)";
}

void WardrobeAndBody::takeOffEverything() {
    if (!metapedCheck()) { ui_.pushToast("Wardrobe", "Requires build 1.0.2.1 MetaPed.", ToastKind::Warning); return; }
    uintptr_t base = game::gameBase();
    Ped self = game::me();
    uint64_t pedPtr = resolvePedPtr(base, self);
    if (!pedPtr) return;

    // Snapshot every removable worn piece + its exact 12-byte key BEFORE stripping so Put Clothes Back works!
    auto worn = readWornPieces();
    std::vector<WornPieceInfo> snap;
    for (const auto& w : worn) {
        if (isStripCategory(w.category) || w.hasKey) snap.push_back(w);
    }
    // Keep existing snapshot if already stripped (avoid wiping saved clothes with empty list!)
    if (!snap.empty()) {
        lastStripped_ = snap;
        lastStrippedModel_ = game::modelOf(self);
        saveStripSnapshot();
    }

    if (stripCatsSafe(base, pedPtr)) {
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Stripped clothes (%zu saved for Put Back).", lastStripped_.size());
        ui_.pushToast("Wardrobe", msg, ToastKind::Success);
    } else {
        metaFaulted_ = true;
        ui_.pushToast("Wardrobe", "MetaPed faulted; disabled.", ToastKind::Error);
    }
}

void WardrobeAndBody::putClothesBack() {
    if (!metapedCheck()) { ui_.pushToast("Wardrobe", "Requires build 1.0.2.1 MetaPed.", ToastKind::Warning); return; }
    if (lastStripped_.empty()) {
        // No saved strip snapshot — fall back to rebuilding the ped's wardrobe look.
        rebuildWardrobeLook();
        return;
    }
    auto pieces = lastStripped_;
    ui_.pushToast("Wardrobe", "Restoring " + std::to_string(pieces.size()) + " saved pieces...", ToastKind::Info, 2.4f);
    jobs::post("Put Clothes Back", [this, pieces]() {
        uintptr_t base = game::gameBase();
        Ped self = game::me();
        uint64_t pedPtr = resolvePedPtr(base, self);
        if (!pedPtr || !game::nativeOk(kWearNative)) {
            ui_.pushToast("Wardrobe", "Could not restore clothes right now.", ToastKind::Warning);
            return;
        }
        int restored = 0;
        for (const auto& wp : pieces) {
            uint8_t key[12] = {};
            if (wp.hasKey) {
                std::memcpy(key, &wp.keyLo, 8);
                std::memcpy(key + 8, &wp.keyHi, 4);
            } else if (!buildKeySafe(base, pedPtr, wp.item, 0, key)) {
                continue;
            }
            if (!isKeyResident(base, key)) {
                requestKey(base, key, game::coords(self));
                for (int i = 0; i < 40 && !isKeyResident(base, key); ++i) WAIT(40);
            }
            uint64_t lo = 0, hi = 0;
            std::memcpy(&lo, key, 8);
            std::memcpy(&hi, key + 8, 4);
            if (vh::invoke<BOOL>(kWearNative, self, lo, hi, TRUE)) ++restored;
            WAIT(15);
        }
        // Rebuild look as a whole so body occlusion updates to match the restored clothes!
        pedPtr = resolvePedPtr(base, game::me());
        if (pedPtr) rebuildPedLookSafe(base, pedPtr, game::me());
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Restored %d of %zu pieces.", restored, pieces.size());
        ui_.pushToast("Clothes Restored", msg, restored > 0 ? ToastKind::Success : ToastKind::Warning, 3.2f);
        if (restored >= int(pieces.size())) {
            lastStripped_.clear();
            saveStripSnapshot();
        }
    });
}

void WardrobeAndBody::rebuildWardrobeLook() {
    if (!metapedCheck()) return;
    uintptr_t base = game::gameBase();
    Ped self = game::me();
    uint64_t pedPtr = resolvePedPtr(base, self);
    if (!pedPtr) return;
    if (rebuildPedLookSafe(base, pedPtr, self)) ui_.pushToast("Wardrobe", "Rebuilding character look...", ToastKind::Success);
    else ui_.pushToast("Wardrobe", "Could not rebuild look.", ToastKind::Warning);
}

void WardrobeAndBody::wearItemHash(uint32_t item, const std::string& label, uint32_t pack) {
    if (!metapedCheck()) { ui_.pushToast("Wardrobe", "Requires build 1.0.2.1 MetaPed.", ToastKind::Warning); return; }
    jobs::post("Wear Clothing", [this, item, label, pack]() {
        uintptr_t base = game::gameBase();
        Ped self = game::me();
        uint64_t pedPtr = resolvePedPtr(base, self);
        if (!pedPtr) return;
        uint8_t key[12] = {};
        if (!buildKeySafe(base, pedPtr, item, pack, key)) return;
        if (!isKeyResident(base, key)) {
            requestKey(base, key, game::coords(self));
            for (int i = 0; i < 60 && !isKeyResident(base, key); ++i) WAIT(50);
        }
        uint64_t lo = 0, hi = 0;
        std::memcpy(&lo, key, 8);
        std::memcpy(&hi, key + 8, 4);
        if (game::nativeOk(kWearNative)) {
            vh::invoke<BOOL>(kWearNative, self, lo, hi, TRUE);
            ui_.pushToast("Equipped", label, ToastKind::Success, 2.2f);
        } else {
            ui_.pushToast("Wardrobe", "Wear native unavailable.", ToastKind::Warning);
        }
    });
}

void WardrobeAndBody::takeOffItemHash(uint32_t item, const std::string& label) {
    if (!game::nativeOk(kTakeOffNative)) return;
    vh::invoke<void>(kTakeOffNative, game::me(), item);
    ui_.pushToast("Removed", label, ToastKind::Info, 2.0f);
}

void WardrobeAndBody::promptWearByHash() {
    ui_.openTextPrompt("Enter clothing item hex hash (e.g. 0x1234ABCD):", "", [this](const std::string& txt) {
        uint32_t h = uint32_t(std::strtoul(txt.c_str(), nullptr, 16));
        if (h) wearItemHash(h, txt);
    }, 24);
}

std::vector<WornPieceInfo> WardrobeAndBody::readWornPieces() {
    std::vector<WornPieceInfo> out;
    if (!metapedCheck()) return out;
    uintptr_t base = game::gameBase();
    uint64_t pedPtr = resolvePedPtr(base, game::me());
    if (!pedPtr) return out;
    std::vector<RawWornRec> buf(256);
    uint32_t cnt = 0;
    if (!readWornRawSafe(base, pedPtr, buf.data(), 256, &cnt)) return out;
    out.reserve(cnt);
    for (uint32_t i = 0; i < cnt; ++i) {
        WornPieceInfo w;
        w.item = buf[i].item;
        w.category = buf[i].category;
        w.keyLo = buf[i].keyLo;
        w.keyHi = buf[i].keyHi;
        w.hasKey = (buf[i].hasKey != 0);
        char cb[16];
        std::snprintf(cb, sizeof(cb), "%08X", buf[i].category);
        w.catName = cb;
        out.push_back(std::move(w));
    }
    return out;
}

void WardrobeAndBody::saveStripSnapshot() const {
    std::ofstream out(stripSnapPath(), std::ios::trunc);
    if (!out) return;
    char mb[24];
    std::snprintf(mb, sizeof(mb), "%016llX", static_cast<unsigned long long>(lastStrippedModel_));
    out << mb << "\n";
    for (const auto& w : lastStripped_) {
        char line[96];
        std::snprintf(line, sizeof(line), "%08X:%08X:%016llX:%08X:%d",
                      w.item, w.category, static_cast<unsigned long long>(w.keyLo), w.keyHi, w.hasKey ? 1 : 0);
        out << line << "\n";
    }
}

void WardrobeAndBody::loadStripSnapshot() {
    lastStripped_.clear();
    lastStrippedModel_ = 0;
    std::ifstream in(stripSnapPath());
    if (!in) return;
    std::string line;
    if (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lastStrippedModel_ = std::strtoull(line.c_str(), nullptr, 16);
    }
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        unsigned int item = 0, cat = 0, hi = 0;
        int hasK = 0;
        unsigned long long lo = 0;
        if (std::sscanf(line.c_str(), "%X:%X:%llX:%X:%d", &item, &cat, &lo, &hi, &hasK) >= 2 && item) {
            WornPieceInfo w;
            w.item = item; w.category = cat; w.keyLo = lo; w.keyHi = hi; w.hasKey = (hasK != 0 && lo != 0);
            char cb[16]; std::snprintf(cb, sizeof(cb), "%08X", cat); w.catName = cb;
            lastStripped_.push_back(std::move(w));
        }
    }
}

void WardrobeAndBody::loadOutfits() {
    outfits_.clear();
    std::ifstream in(outfitsPath());
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t bar = line.find('|');
        if (bar == std::string::npos) continue;
        SavedOutfit o;
        o.name = line.substr(0, bar);
        std::stringstream ss(line.substr(bar + 1));
        std::string tok;
        while (std::getline(ss, tok, ',')) {
            WornPieceInfo w;
            unsigned int item = 0, cat = 0, hi = 0;
            unsigned long long lo = 0;
            if (tok.find(':') != std::string::npos &&
                std::sscanf(tok.c_str(), "%X:%X:%llX:%X", &item, &cat, &lo, &hi) == 4 && item) {
                w.item = item; w.category = cat; w.keyLo = lo; w.keyHi = hi; w.hasKey = (lo != 0);
                o.pieces.push_back(std::move(w));
            } else {
                uint32_t h = uint32_t(std::strtoul(tok.c_str(), nullptr, 16));
                if (h) { w.item = h; o.pieces.push_back(std::move(w)); }
            }
        }
        if (!o.name.empty() && !o.pieces.empty()) outfits_.push_back(std::move(o));
    }
}

void WardrobeAndBody::saveOutfits() const {
    std::ofstream out(outfitsPath(), std::ios::trunc);
    if (!out) return;
    for (const auto& o : outfits_) {
        out << o.name << "|";
        for (size_t i = 0; i < o.pieces.size(); ++i) {
            if (i > 0) out << ",";
            const auto& w = o.pieces[i];
            char b[96];
            if (w.hasKey) {
                std::snprintf(b, sizeof(b), "%08X:%08X:%016llX:%08X",
                              w.item, w.category, static_cast<unsigned long long>(w.keyLo), w.keyHi);
            } else {
                std::snprintf(b, sizeof(b), "%08X", w.item);
            }
            out << b;
        }
        out << "\n";
    }
}

void WardrobeAndBody::saveCurrentOutfit(const std::string& name) {
    auto worn = readWornPieces();
    if (worn.empty()) { ui_.pushToast("Outfits", "No live worn pieces read.", ToastKind::Warning); return; }
    SavedOutfit o;
    o.name = name.empty() ? ("Outfit #" + std::to_string(outfits_.size() + 1)) : name;
    o.pieces = std::move(worn);
    outfits_.push_back(std::move(o));
    saveOutfits();
    ui_.pushToast("Outfit Saved", outfits_.back().name, ToastKind::Success);
    ui_.requestPageRebuild("wardrobe_outfits");
}

void WardrobeAndBody::applySavedOutfit(size_t idx) {
    if (idx >= outfits_.size() || !metapedCheck()) return;
    const auto o = outfits_[idx];
    jobs::post("Wear Outfit", [this, o]() {
        uintptr_t base = game::gameBase();
        Ped self = game::me();
        uint64_t pedPtr = resolvePedPtr(base, self);
        if (!pedPtr || !game::nativeOk(kWearNative)) return;
        int okCount = 0;
        for (const auto& w : o.pieces) {
            uint8_t key[12] = {};
            if (w.hasKey) {
                std::memcpy(key, &w.keyLo, 8);
                std::memcpy(key + 8, &w.keyHi, 4);
            } else if (!buildKeySafe(base, pedPtr, w.item, 0, key)) {
                continue;
            }
            if (!isKeyResident(base, key)) {
                requestKey(base, key, game::coords(self));
                for (int i = 0; i < 40 && !isKeyResident(base, key); ++i) WAIT(40);
            }
            uint64_t lo = 0, hi = 0;
            std::memcpy(&lo, key, 8);
            std::memcpy(&hi, key + 8, 4);
            if (vh::invoke<BOOL>(kWearNative, self, lo, hi, TRUE)) ++okCount;
            WAIT(15);
        }
        pedPtr = resolvePedPtr(base, game::me());
        if (pedPtr) rebuildPedLookSafe(base, pedPtr, game::me());
        ui_.pushToast("Outfit Applied", o.name + " (" + std::to_string(okCount) + " pcs)", ToastKind::Success);
    });
}

void WardrobeAndBody::deleteSavedOutfit(size_t idx) {
    if (idx >= outfits_.size()) return;
    std::string nm = outfits_[idx].name;
    outfits_.erase(outfits_.begin() + idx);
    saveOutfits();
    ui_.pushToast("Deleted Outfit", nm, ToastKind::Info);
    ui_.requestPageRebuild("wardrobe_outfits");
}

void WardrobeAndBody::applyBodyShapeNow() {
    if (!bodyCheck()) { ui_.pushToast("Body Shape", "Requires build 1.0.2.1.", ToastKind::Warning); return; }
    uintptr_t base = game::gameBase();
    uint64_t pedPtr = resolvePedPtr(base, game::me());
    if (!pedPtr) return;
    uintptr_t store = findBodyStore(base, pedPtr);
    const auto& sl = bodySliders();
    int setCount = 0;
    if (store) {
        for (size_t i = 0; i < sl.size() && i < 36; ++i) {
            float v = std::clamp(bs_.values[i], -0.5f, 1.5f);
            if (v == 0.0f) continue;
            if (v > 0.0f || !sl[i].less) { callSetParam(base, store, sl[i].more, v); ++setCount; }
            else { callSetParam(base, store, sl[i].less, -v); ++setCount; }
        }
    }
    if (bs_.sizePct > 100.1f) {
        setPedScaleSafe(pedPtr, std::clamp(bs_.sizePct / 100.0f, ownSize_, 1.25f));
    }
    if (setCount > 0 || bs_.sizePct > 100.1f) bs_.keepApplied = true;
}

void WardrobeAndBody::resetBodyShape() {
    for (float& v : bs_.values) v = 0.0f;
    bs_.sizePct = 100.0f;
    bs_.keepApplied = false;
    if (bodyCheck()) {
        uintptr_t base = game::gameBase();
        uint64_t pedPtr = resolvePedPtr(base, game::me());
        if (pedPtr) setPedScaleSafe(pedPtr, 1.0f);
    }
    ui_.pushToast("Body Shape", "Sliders & size reset to default.", ToastKind::Info);
}

void WardrobeAndBody::turnOffAll() {
    bs_.keepApplied = false;
}

void WardrobeAndBody::tick(double now) {
    if (!bs_.keepApplied || now < nextBodyTick_) return;
    nextBodyTick_ = now + 0.15;
    if (!bodyCheck()) return;
    uintptr_t base = game::gameBase();
    uint64_t pedPtr = resolvePedPtr(base, game::me());
    if (!pedPtr) return;
    if (bs_.sizePct > 100.1f) setPedScaleSafe(pedPtr, std::clamp(bs_.sizePct / 100.0f, 1.0f, 1.25f));
}

}  // namespace vf
