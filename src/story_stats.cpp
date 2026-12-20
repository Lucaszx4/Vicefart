#include "story_stats.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <windows.h>
#include "game_helpers.h"
#include "jobs.h"
#include "main.h"
#include "natives.h"

namespace vf {

namespace {

// ---- Criminal Profile natives (1.0.2.1) ----
constexpr uint64_t kCrimGetScore = 0xDBC5FD94E329B1B7ull;
constexpr uint64_t kCrimSetScore = 0x4FA3A918D3A62600ull;
constexpr uint64_t kCrimGetProfile = 0x6FD083FFCF8D1155ull;
constexpr uint64_t kCrimGetCond = 0x8E7E5529D775CC9Full;
constexpr uint64_t kCrimSetCond = 0xB99BA0E3611EFFBBull;
constexpr uint32_t kCharKey[2] = {0x257E5BACu, 0x2FE5AF54u};  // jason, lucia
const char* const kCharName[2] = {"Jason", "Lucia"};
const float kCrimScores[4] = {0.0f, -26.0f, -56.0f, -85.0f};
const int kCrimProfVals[4] = {7, 5, 4, 2};
const char* const kCrimLabels[5] = {"Professional", "Hardened", "Violent", "Psycho", "Irredeemable"};

// ---- Relationship natives + 1.0.2.1 object ----
constexpr uint64_t kRelSet = 0xE511D254B392363Dull;
constexpr uint64_t kRelGrade = 0x3F29BC097139E9E0ull;
constexpr uint64_t kRelGet = 0x90E741FD01D39097ull;
constexpr uintptr_t kRelObjPtrRva = 0x0A94B7A8u;
constexpr uintptr_t kRelHigh = 0x188, kRelLow = 0x18C, kRelBlocked = 0x191;

// ---- Training VM structures (1.0.2.1) ----
struct TrainValue { int level, points, sessions; };
struct TrainRecord {
    uint32_t character;
    int body, weight, weightPoints;
    float weightChange;
    TrainValue strength, cardio;
    int focusLevel, focusPoints, updateStamp;
};
struct MapHeader {
    uintptr_t type;
    uint32_t count, capacity;
    uintptr_t stride, flags, descriptor;
};
struct MapEntry { uint64_t bucket, key; uintptr_t owner; };
struct CharOwner {
    uint8_t prefix[12];
    uint32_t character, index, scope;
    uint8_t otherFields[56];
    uintptr_t physique;
};
constexpr uint32_t kTrainScopes[2] = {0x25350E5Cu, 0xB3634B85u};
constexpr uint64_t kSetAttrNative = 0xC9441974E6FA0BD7ull;

// ---- Wallet / BuckMe 1.0.2.1 RVAs & signatures (Kerosene wallet.cpp, MIT) ----
constexpr uint32_t kMoneyItem = 0x7C407083u;
constexpr uint32_t kBucketWallet = 0x96F2DE61u, kBucketBank = 0x545AA73Au;
constexpr uint64_t kQtyOff = 0x18, kDefOff = 0x38, kDefHashOff = 0x08;
constexpr uint64_t kInfoRva = 0x0AB56E38u, kPedHandleOff = 0x9C;
constexpr uint64_t kEntityFromHandleRva = 0x050AB0D0u;
constexpr uint64_t kBankRva = 0x00B7C910u, kStashRva = 0x00B7C990u, kCashRva = 0x00B7C9E0u, kTotalRva = 0x00B7CA30u;
constexpr uint64_t kReadyRva = 0x00129270u, kCurrencyDefRva = 0x03338D40u;
constexpr uint64_t kForEachRva = 0x02EB7360u, kItemLookupRva = 0x02EB6CA0u;
constexpr uint64_t kCopy16Rva = 0x008D04C0u, kNoopRva = 0x00004380u, kHudRva = 0x00B7CA60u;
constexpr uint64_t kPedEntityRva = 0x0526E340u, kPayRva = 0x011FC930u, kNoTxRva = 0x0AB3CD80u, kQueryOff = 0x198;
constexpr uint32_t kPayReason = 0xBC9403C8u;
constexpr uint64_t kNewTxRva = 0x02EC2410u, kFindSlotsRva = 0x008F8C70u, kMakeChgRva = 0x02EBA520u;
constexpr uint64_t kAddChgRva = 0x015A4F20u, kFreeChgRva = 0x00BFE920u, kCommitRva = 0x00DAABA0u;
constexpr uint64_t kFreeRva = 0x04D9C130u, kNoItemIdRva = 0x0ABB6900u, kTxChgOff = 0x16C;
constexpr int64_t kWalletCap = 20000LL;
constexpr uint32_t kSlotSize = 0x38;

struct alignas(16) Callback16 { void* payload[10]; void* invoke; void* copy; void* destroy; };
struct alignas(16) SlotList { uint32_t capacity, count; uint8_t* data; uint8_t own[4 * kSlotSize]; };
struct ItemScan { uint64_t (__fastcall* lookup)(uint64_t, uint16_t, uint32_t, uint32_t); uint32_t count; uint64_t items[8]; };
struct Purse { uint64_t inv = 0, storage = 0, query = 0; uint32_t id = 0; };

struct Sig12 { uint32_t rva; uint8_t b[12]; };
const Sig12 kWalletSigs[] = {
    {uint32_t(kHudRva), {0x48, 0x83, 0xEC, 0x48, 0x48, 0x8D, 0x44, 0x24, 0x40, 0x4C, 0x8D, 0x5C}},
    {uint32_t(kBankRva), {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x1D, 0xA5, 0xFD, 0x09, 0x48}},
    {uint32_t(kStashRva), {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x9D, 0xA4, 0xFD, 0x09, 0x48}},
    {uint32_t(kCashRva), {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x4D, 0xA4, 0xFD, 0x09, 0x48}},
    {uint32_t(kTotalRva), {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0xFD, 0xA3, 0xFD, 0x09, 0x48}},
    {uint32_t(kReadyRva), {0x48, 0x89, 0xD0, 0x48, 0x85, 0xD2, 0x74, 0x0A, 0x89, 0xCA, 0x48, 0x89}},
    {uint32_t(kCurrencyDefRva), {0x56, 0x48, 0x8B, 0x05, 0x58, 0xE8, 0x87, 0x07, 0x48, 0x85, 0xC0, 0x74}},
    {uint32_t(kForEachRva), {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0xF8, 0x00, 0x00, 0x00}},
    {uint32_t(kItemLookupRva), {0x56, 0x57, 0x66, 0x85, 0xD2, 0x74, 0x6D, 0x0F, 0xB7, 0xD2, 0xC1, 0xE2}},
    {uint32_t(kEntityFromHandleRva), {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0}},
};
const Sig12 kPaySigs[] = {
    {uint32_t(kPedEntityRva), {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB, 0x48, 0x85}},
    {uint32_t(kPayRva), {0x4D, 0x85, 0xC9, 0x0F, 0x8F, 0xA7, 0x7E, 0xCC, 0x01, 0x8B, 0x05, 0x41}},
    {uint32_t(kNewTxRva), {0x48, 0x83, 0xEC, 0x28, 0x89, 0xD0, 0x48, 0x8D, 0x54, 0x24, 0x27, 0x44}},
    {uint32_t(kFindSlotsRva), {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81}},
    {uint32_t(kMakeChgRva), {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x48}},
    {uint32_t(kAddChgRva), {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00}},
    {uint32_t(kFreeChgRva), {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48}},
    {uint32_t(kCommitRva), {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xD6, 0x49, 0x8B}},
};

bool peekSafe(uintptr_t a, void* out, size_t n) {
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool writeSafe64(uintptr_t a, int64_t v) {
    __try { *reinterpret_cast<volatile int64_t*>(a) = v; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool writeSafeBytes(uintptr_t a, const void* src, size_t n) {
    __try { std::memcpy(reinterpret_cast<void*>(a), src, n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool verifySigs(const Sig12* sigs, size_t count) {
    if (!game::isBuild1021()) return false;
    uintptr_t base = game::gameBase();
    for (size_t i = 0; i < count; ++i) {
        uint8_t cur[12] = {};
        if (!peekSafe(base + sigs[i].rva, cur, 12) || std::memcmp(cur, sigs[i].b, 12) != 0) return false;
    }
    return true;
}

uint32_t __fastcall collectCashItem(void* payload, uint64_t element, uint32_t variant) {
    auto* scan = *static_cast<ItemScan**>(payload);
    uint64_t list = *reinterpret_cast<const uint64_t*>(element + 0x08);
    uint16_t cnt = *reinterpret_cast<const uint16_t*>(element + 0x10);
    uint64_t item = scan->lookup(list, cnt, kMoneyItem, variant);
    if (item && scan->count < 8) scan->items[scan->count++] = item;
    return 1;
}

bool callBalance(uintptr_t rva, int64_t* out) {
    __try { *out = reinterpret_cast<int64_t(__fastcall*)()>(rva)(); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool callHud(uintptr_t rva, int64_t t, int64_t c, int64_t s, int64_t b) {
    __try { reinterpret_cast<void(__fastcall*)(int64_t, int64_t, int64_t, int64_t)>(rva)(t, c, s, b); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool getPurse(uintptr_t base, const Ped& who, Purse* out) {
    *out = Purse{};
    alignas(16) const Ped ref = who;
    __try {
        uint64_t ent = reinterpret_cast<uint64_t(__fastcall*)(const void*)>(base + kPedEntityRva)(&ref);
        if (!ent) return false;
        uint32_t h = *reinterpret_cast<const uint32_t*>(ent + kPedHandleOff);
        if (!h) return false;
        uint64_t inv = reinterpret_cast<uint64_t(__fastcall*)(uint32_t)>(base + kEntityFromHandleRva)(h);
        if (!inv) return false;
        out->inv = inv;
        out->id = *reinterpret_cast<const uint32_t*>(inv + 0x0C);
        out->storage = *reinterpret_cast<const uint64_t*>(inv + 0x10);
        out->query = *reinterpret_cast<const uint64_t*>(inv + kQueryOff);
        return out->query != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int collectBucket(uintptr_t base, uint64_t inv, uint32_t bucket, ItemScan* scan) {
    __try {
        uint32_t id = *reinterpret_cast<const uint32_t*>(inv + 0x0C);
        uint64_t st = *reinterpret_cast<const uint64_t*>(inv + 0x10);
        if (!reinterpret_cast<uint32_t(__fastcall*)(uint32_t, uint64_t)>(base + kReadyRva)(id, st)) return 1;
        void* def = reinterpret_cast<void*(__fastcall*)(uint32_t)>(base + kCurrencyDefRva)(bucket);
        if (!def) return 2;
        Callback16 cb{};
        cb.payload[0] = scan;
        cb.invoke = reinterpret_cast<void*>(&collectCashItem);
        cb.copy = reinterpret_cast<void*>(base + kCopy16Rva);
        cb.destroy = reinterpret_cast<void*>(base + kNoopRva);
        reinterpret_cast<void(__fastcall*)(uint64_t, void*, void*)>(base + kForEachRva)(inv, def, &cb);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 3;
    }
}

int payWalletTx(uintptr_t base, const Purse& p, int64_t amount) {
    __try {
        if (!reinterpret_cast<uint32_t(__fastcall*)(uint32_t, uint64_t)>(base + kReadyRva)(p.id, p.storage)) return 1;
        uint32_t none = *reinterpret_cast<const uint32_t*>(base + kNoTxRva);
        uint32_t tx = none;
        uint8_t fl = 0;
        reinterpret_cast<void(__fastcall*)(uint64_t, uint32_t*, uint32_t, int64_t, uint32_t, const uint8_t*)>(base + kPayRva)(
            p.query, &tx, kMoneyItem, amount, kPayReason, &fl);
        return tx != none ? 0 : 2;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 3;
    }
}

int payBankTx(uintptr_t base, const Purse& p, int64_t amount, int64_t* fitsOut) {
    *fitsOut = 0;
    __try {
        if (!reinterpret_cast<uint32_t(__fastcall*)(uint32_t, uint64_t)>(base + kReadyRva)(p.id, p.storage)) return 1;
        void* def = reinterpret_cast<void*(__fastcall*)(uint32_t)>(base + kCurrencyDefRva)(kBucketBank);
        if (!def) return 2;
        uint32_t none = *reinterpret_cast<const uint32_t*>(base + kNoTxRva);
        uint32_t txId = none;
        uint64_t tx = reinterpret_cast<uint64_t(__fastcall*)(uint64_t, uint32_t, uint8_t, uint32_t)>(base + kNewTxRva)(p.query, kPayReason, 0, 0);
        if (!tx) return 2;
        SlotList slots{4, 0, nullptr, {}};
        slots.data = slots.own;
        bool ok = reinterpret_cast<uint8_t(__fastcall*)(uint64_t, uint32_t, int64_t, SlotList*, void*, void*)>(base + kFindSlotsRva)(
            p.query, kMoneyItem, amount, &slots, def, nullptr) != 0;
        for (uint32_t k = 0; ok && slots.data && k < slots.count && k < 64; ++k) {
            const uint8_t* slot = slots.data + k * kSlotSize;
            uint32_t slotId = *reinterpret_cast<const uint32_t*>(slot + 0x30);
            int64_t part = *reinterpret_cast<const int64_t*>(slot + 0x20);
            if (!slotId || !*reinterpret_cast<const uint64_t*>(slot) || !*reinterpret_cast<const uint64_t*>(slot + 8) || part <= 0) continue;
            alignas(16) uint8_t chg[0x200] = {};
            alignas(16) uint8_t id16[16];
            std::memcpy(id16, reinterpret_cast<const void*>(base + kNoItemIdRva), 16);
            reinterpret_cast<void(__fastcall*)(void*, uint32_t, int64_t, const uint8_t*, uint32_t, uint8_t, uint32_t, const uint8_t*, uint64_t, uint8_t)>(base + kMakeChgRva)(
                chg, kMoneyItem, part, slot, slotId, 0, kPayReason, id16, 0, 1);
            reinterpret_cast<void(__fastcall*)(uint64_t, void*, uint8_t)>(base + kAddChgRva)(tx, chg, 0);
            reinterpret_cast<void(__fastcall*)(void*)>(base + kFreeChgRva)(chg);
            *fitsOut += part;
        }
        if (*reinterpret_cast<const uint32_t*>(tx + kTxChgOff))
            reinterpret_cast<void(__fastcall*)(uint64_t, uint32_t*, uint64_t*)>(base + kCommitRva)(p.query, &txId, &tx);
        else
            (*reinterpret_cast<void(__fastcall***)(uint64_t, uint32_t)>(tx))[3](tx, 1);
        if (slots.data && slots.data != slots.own)
            reinterpret_cast<void(__fastcall*)(void*)>(base + kFreeRva)(slots.data);
        if (txId != none) return 0;
        return ok && slots.count && !*fitsOut ? 4 : 2;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 3;
    }
}

__declspec(noinline) void invokeRelSet(int pts) { vh::invoke<void>(kRelSet, pts, 0); }
__declspec(noinline) void invokeRelGrade(int gr) { vh::invoke<void>(kRelGrade, gr); }

uintptr_t relObject() {
    if (!game::isBuild1021()) return 0;
    uintptr_t obj = 0;
    if (!peekSafe(game::gameBase() + kRelObjPtrRva, &obj, sizeof(obj)) || obj < 0x10000) return 0;
    int hi = 0, lo = 0; uint8_t bl = 0;
    if (!peekSafe(obj + kRelHigh, &hi, 4) || !peekSafe(obj + kRelLow, &lo, 4) || !peekSafe(obj + kRelBlocked, &bl, 1)) return 0;
    if (lo < 0 || hi > 100 || lo > hi || bl > 1) return 0;
    return obj;
}

bool relWritePoints(uintptr_t obj, int pts) {
    int* hi = reinterpret_cast<int*>(obj + kRelHigh);
    int* lo = reinterpret_cast<int*>(obj + kRelLow);
    uint8_t* bl = reinterpret_cast<uint8_t*>(obj + kRelBlocked);
    __try {
        int oh = *hi, ol = *lo; uint8_t ob = *bl;
        __try {
            if (pts > oh) *hi = pts;
            if (pts < ol) *lo = pts;
            *bl = 0;
            invokeRelSet(pts);
        } __finally {
            *hi = oh; *lo = ol; *bl = ob;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool relWriteGrade(uintptr_t obj, int gr) {
    uint8_t* bl = reinterpret_cast<uint8_t*>(obj + kRelBlocked);
    __try {
        uint8_t ob = *bl;
        __try {
            *bl = 0;
            invokeRelGrade(gr);
        } __finally {
            *bl = ob;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

StoryStats::StoryStats(UiRenderer& ui) : ui_(ui) {}

const std::vector<std::string>& StoryStats::criminalNames() {
    static const std::vector<std::string> v = {"Professional", "Hardened", "Violent", "Psycho", "Irredeemable"};
    return v;
}

void StoryStats::turnOffAll() {
    st_.crimLock[0] = st_.crimLock[1] = false;
    st_.relLock = false;
    st_.trainLock[0] = st_.trainLock[1] = false;
    st_.lockWallet = false;
    st_.lockBuckMe = false;
}

bool StoryStats::criminalSupported() const {
    return game::nativeOk(kCrimGetScore) && game::nativeOk(kCrimSetScore) &&
           game::nativeOk(kCrimGetCond) && game::nativeOk(kCrimSetCond);
}

std::string StoryStats::criminalText(int who) const {
    if (!criminalSupported()) return "N/A";
    who = std::clamp(who, 0, 1);
    int cond = vh::invoke<int>(kCrimGetCond, kCharKey[who]);
    if (cond == 3) return "Irredeemable";
    int prof = game::nativeOk(kCrimGetProfile) ? vh::invoke<int>(kCrimGetProfile, kCharKey[who]) : 0;
    for (int i = 0; i < 4; ++i) if (kCrimProfVals[i] == prof) return kCrimLabels[i];
    float s = vh::invoke<float>(kCrimGetScore, kCharKey[who]);
    return s > -11.0f ? "Professional" : (s > -41.0f ? "Hardened" : (s > -71.0f ? "Violent" : "Psycho"));
}

void StoryStats::applyCriminalProfile(int who, int idx) {
    if (!criminalSupported()) { ui_.pushToast("Criminal Profile", "Natives unavailable.", ToastKind::Warning); return; }
    who = std::clamp(who, 0, 1);
    idx = std::clamp(idx, 0, 4);
    st_.crimPick[who] = idx;
    if (idx == 4) {
        vh::invoke<void>(kCrimSetCond, kCharKey[who], 3);
    } else {
        if (vh::invoke<int>(kCrimGetCond, kCharKey[who]) != 0) vh::invoke<void>(kCrimSetCond, kCharKey[who], 0);
        vh::invoke<void>(kCrimSetScore, kCharKey[who], kCrimScores[idx]);
    }
    st_.crimScore[who] = vh::invoke<float>(kCrimGetScore, kCharKey[who]);
    crimLockScore_[who] = st_.crimScore[who];
    crimLockCond_[who] = vh::invoke<int>(kCrimGetCond, kCharKey[who]);
    ui_.pushToast("Criminal Profile", std::string(kCharName[who]) + " -> " + criminalText(who), ToastKind::Success);
}

void StoryStats::applyCriminalScore(int who) {
    if (!criminalSupported()) return;
    who = std::clamp(who, 0, 1);
    if (vh::invoke<int>(kCrimGetCond, kCharKey[who]) == 3) vh::invoke<void>(kCrimSetCond, kCharKey[who], 0);
    float s = std::clamp(st_.crimScore[who], -100.0f, 10.0f);
    vh::invoke<void>(kCrimSetScore, kCharKey[who], s);
    crimLockScore_[who] = s;
    crimLockCond_[who] = 0;
}

std::string StoryStats::relationshipText() const {
    if (!game::nativeOk(kRelGet)) return "N/A";
    int v = vh::invoke<int>(kRelGet);
    return std::to_string(v) + " / 100";
}

void StoryStats::applyRelationship(int points) {
    points = std::clamp(points, 0, 100);
    st_.relTarget = points;
    uintptr_t obj = relObject();
    if (!obj) {
        ui_.pushToast("Relationship", "Requires build 1.0.2.1 story object.", ToastKind::Warning);
        return;
    }
    if (relWritePoints(obj, points)) {
        relLockedVal_ = points;
        relPendingPts_ = points;
        relGradePending_ = true;
        relGradeDue_ = double(GetTickCount64()) / 1000.0 + 0.25;
        ui_.pushToast("Relationship", "Set to " + std::to_string(points) + " / 100", ToastKind::Success);
    } else {
        ui_.pushToast("Relationship", "Memory write faulted.", ToastKind::Error);
    }
}

std::string StoryStats::trainingStatus() const { return trainStatus_; }

void StoryStats::scanTrainingNow() {
    if (!game::isBuild1021()) {
        trainStatus_ = "N/A (1.0.2.1 only)";
        ui_.pushToast("Training", "Only supported on build 1.0.2.1.", ToastKind::Warning);
        return;
    }
    trainStatus_ = "Scanning VM...";
    jobs::post("Scan Training VM", [this]() {
        uintptr_t img = game::gameBase();
        uintptr_t base = 0, size = 0;
        if (!peekSafe(img + 0xABCE178u, &base, 8) || !peekSafe(img + 0xABCE1B0u, &size, 8) ||
            !base || size < 4096 || size > 64 * 1024 * 1024) {
            trainStatus_ = "Arena unavailable";
            return;
        }
        uintptr_t mapType = img + 0xABC4750u;
        trainField_[0] = trainField_[1] = 0;
        int foundCount = 0;
        double slice = double(GetTickCount64()) / 1000.0;
        for (uintptr_t p = base; p + sizeof(MapHeader) <= base + size; p += 8) {
            MapHeader h{};
            if (peekSafe(p, &h, sizeof(h)) && h.type == mapType && h.stride == sizeof(MapEntry) &&
                h.count > 0 && h.count <= h.capacity && h.capacity <= 256 &&
                p + sizeof(h) + h.capacity * sizeof(MapEntry) <= base + size) {
                for (uint32_t i = 0; i < h.capacity; ++i) {
                    MapEntry e{};
                    if (!peekSafe(p + sizeof(h) + i * sizeof(e), &e, sizeof(e))) break;
                    for (int who = 0; who < 2; ++who) {
                        if (e.key != kCharKey[who] || e.owner < base || e.owner + sizeof(CharOwner) > base + size) continue;
                        CharOwner ow{};
                        if (!peekSafe(e.owner, &ow, sizeof(ow))) continue;
                        if (ow.character != kCharKey[who] || ow.index != uint32_t(who) || ow.scope != kTrainScopes[who]) continue;
                        if (ow.physique < base || ow.physique + 8 + sizeof(TrainRecord) > base + size) continue;
                        TrainRecord r{};
                        if (!peekSafe(ow.physique + 8, &r, sizeof(r)) || r.character != kCharKey[who]) continue;
                        trainField_[who] = ow.physique + 8;
                        st_.trainStrength[who] = std::clamp(r.strength.level, 0, who == 1 ? 4 : 3);
                        st_.trainCardio[who] = std::clamp(r.cardio.level, 0, 3);
                        st_.trainFocus[who] = std::clamp(r.focusLevel, 0, 3);
                        ++foundCount;
                    }
                }
            }
            if ((p & 0x3FFF) == 0 && double(GetTickCount64()) / 1000.0 - slice >= 0.004) {
                WAIT(0);
                slice = double(GetTickCount64()) / 1000.0;
            }
        }
        trainStatus_ = foundCount > 0 ? ("Ready (" + std::to_string(foundCount) + "/2 found)") : "Not found in VM";
        ui_.pushToast("Training VM", trainStatus_, foundCount > 0 ? ToastKind::Success : ToastKind::Warning);
    });
}

void StoryStats::applyTraining(int who) {
    who = std::clamp(who, 0, 1);
    if (!trainField_[who]) {
        ui_.pushToast("Training", "Press 'Scan Training Data' first.", ToastKind::Warning);
        return;
    }
    TrainRecord r{};
    if (!peekSafe(trainField_[who], &r, sizeof(r)) || r.character != kCharKey[who]) {
        ui_.pushToast("Training", "Record moved; rescan VM.", ToastKind::Warning);
        trainField_[who] = 0;
        return;
    }
    r.strength.level = std::clamp(st_.trainStrength[who], 0, who == 1 ? 4 : 3);
    r.cardio.level = std::clamp(st_.trainCardio[who], 0, 3);
    r.focusLevel = std::clamp(st_.trainFocus[who], 0, 3);
    r.body = std::min(r.strength.level, 3) * 4 + r.weight;
    if (writeSafeBytes(trainField_[who], &r, sizeof(r))) {
        if (game::nativeOk(kSetAttrNative)) {
            vh::invoke<void>(kSetAttrNative, kCharKey[who], 30, 100 + std::min(r.strength.level, 3) * 10);
            vh::invoke<void>(kSetAttrNative, kCharKey[who], 31, 100 + r.cardio.level * 10);
        }
        ui_.pushToast("Training", std::string(kCharName[who]) + " updated!", ToastKind::Success);
    }
}

bool StoryStats::walletSupported() const {
    static int st = 0;
    if (walletFaulted_) return false;
    if (st == 0) st = verifySigs(kWalletSigs, sizeof(kWalletSigs) / sizeof(kWalletSigs[0])) ? 1 : -1;
    return st > 0;
}

void StoryStats::readBalances(int64_t* cash, int64_t* stash, int64_t* bank, int64_t* total) const {
    if (cash) *cash = -1; if (stash) *stash = -1; if (bank) *bank = -1; if (total) *total = -1;
    if (!walletSupported()) return;
    uintptr_t b = game::gameBase();
    int64_t v = 0;
    if (cash && callBalance(b + kCashRva, &v)) *cash = v;
    if (stash && callBalance(b + kStashRva, &v)) *stash = v;
    if (bank && callBalance(b + kBankRva, &v)) *bank = v;
    if (total && callBalance(b + kTotalRva, &v)) *total = v;
}

std::string StoryStats::walletStatusText() const {
    if (walletFaulted_) return "Disabled (fault)";
    return walletSupported() ? "1.0.2.1 Verified" : "N/A (build mismatch)";
}

void StoryStats::walletAddExact(int64_t amount) {
    if (!walletSupported() || amount <= 0) { ui_.pushToast("Wallet", "Unavailable on this build.", ToastKind::Warning); return; }
    if (!verifySigs(kPaySigs, sizeof(kPaySigs) / sizeof(kPaySigs[0]))) {
        ui_.pushToast("Wallet", "Transaction sig mismatch.", ToastKind::Warning);
        return;
    }
    int64_t cur = 0, s = 0, bk = 0, tot = 0;
    readBalances(&cur, &s, &bk, &tot);
    int64_t room = kWalletCap - std::max<int64_t>(0, cur);
    if (room <= 0) { ui_.pushToast("Wallet Full", "Wallet cap is $20,000 (use BuckMe for more).", ToastKind::Warning); return; }
    int64_t add = std::min(amount, room);
    uintptr_t base = game::gameBase();
    Purse p;
    if (!getPurse(base, game::me(), &p)) { ui_.pushToast("Wallet", "No wallet on current ped.", ToastKind::Warning); return; }
    int r = payWalletTx(base, p, add);
    if (r == 3) walletFaulted_ = true;
    if (r == 0) {
        readBalances(&cur, &s, &bk, &tot);
        callHud(base + kHudRva, tot, cur, s, bk);
        ui_.pushToast("Wallet Added", "+$" + std::to_string(add) + " (now $" + std::to_string(cur) + ")", ToastKind::Success);
    } else {
        ui_.pushToast("Wallet", "Transaction refused (code " + std::to_string(r) + ").", ToastKind::Warning);
    }
}

void StoryStats::walletSetExact(int64_t amount) {
    if (!walletSupported()) return;
    amount = std::clamp<int64_t>(amount, 1, kWalletCap);
    uintptr_t base = game::gameBase();
    Purse p;
    if (!getPurse(base, game::me(), &p)) { ui_.pushToast("Wallet", "No wallet on current ped.", ToastKind::Warning); return; }
    ItemScan scan{reinterpret_cast<uint64_t(__fastcall*)(uint64_t, uint16_t, uint32_t, uint32_t)>(base + kItemLookupRva), 0, {}};
    if (collectBucket(base, p.inv, kBucketWallet, &scan) != 0 || scan.count == 0) {
        walletAddExact(amount);
        return;
    }
    uint64_t def = 0; uint32_t tp = 0; int64_t curQ = 0;
    if (!peekSafe(scan.items[0] + kDefOff, &def, 8) || !def || !peekSafe(def + kDefHashOff, &tp, 4) ||
        tp != kMoneyItem || !peekSafe(scan.items[0] + kQtyOff, &curQ, 8)) {
        ui_.pushToast("Wallet", "Cash item check failed.", ToastKind::Warning);
        return;
    }
    int64_t c = 0, s = 0, bk = 0, tot = 0;
    readBalances(&c, &s, &bk, &tot);
    int64_t target = std::max<int64_t>(1, curQ + (amount - c));
    if (writeSafe64(scan.items[0] + kQtyOff, target)) {
        readBalances(&c, &s, &bk, &tot);
        callHud(base + kHudRva, tot, c, s, bk);
        ui_.pushToast("Wallet Set", "Cash set to $" + std::to_string(c), ToastKind::Success);
    }
}

void StoryStats::buckMeDeposit(int64_t amount) {
    if (!walletSupported() || amount <= 0) return;
    if (!verifySigs(kPaySigs, sizeof(kPaySigs) / sizeof(kPaySigs[0]))) {
        ui_.pushToast("BuckMe", "Bank transaction sig mismatch.", ToastKind::Warning);
        return;
    }
    uintptr_t base = game::gameBase();
    Purse p;
    if (!getPurse(base, game::me(), &p)) { ui_.pushToast("BuckMe", "Only Jason & Lucia have BuckMe.", ToastKind::Warning); return; }
    int64_t fits = 0;
    int r = payBankTx(base, p, amount, &fits);
    if (r == 3) walletFaulted_ = true;
    if (r == 0) ui_.pushToast("BuckMe Deposit", "+$" + std::to_string(fits) + " booked via bank transaction.", ToastKind::Success);
    else if (r == 4) ui_.pushToast("BuckMe Full", "Account reached story tier limit.", ToastKind::Warning);
    else ui_.pushToast("BuckMe", "Deposit refused (code " + std::to_string(r) + ").", ToastKind::Warning);
}

void StoryStats::tickLocks(double now) {
    if (criminalSupported() && now >= nextCrimTick_) {
        nextCrimTick_ = now + 1.0;
        for (int who = 0; who < 2; ++who) {
            if (!st_.crimLock[who]) continue;
            if (vh::invoke<int>(kCrimGetCond, kCharKey[who]) != crimLockCond_[who])
                vh::invoke<void>(kCrimSetCond, kCharKey[who], crimLockCond_[who]);
            if (std::fabs(vh::invoke<float>(kCrimGetScore, kCharKey[who]) - crimLockScore_[who]) > 0.5f)
                vh::invoke<void>(kCrimSetScore, kCharKey[who], crimLockScore_[who]);
        }
    }
    if (relGradePending_ && now >= relGradeDue_) {
        relGradePending_ = false;
        if (uintptr_t obj = relObject()) {
            int gr = relPendingPts_ < 21 ? 0 : (relPendingPts_ < 61 ? 1 : (relPendingPts_ < 86 ? 2 : 3));
            relWriteGrade(obj, gr);
        }
    }
    if (st_.relLock && relLockedVal_ >= 0 && now >= nextRelTick_) {
        nextRelTick_ = now + 2.0;
        if (game::nativeOk(kRelGet) && vh::invoke<int>(kRelGet) != relLockedVal_) {
            if (uintptr_t obj = relObject()) relWritePoints(obj, relLockedVal_);
        }
    }
    if (st_.trainLock[0] || st_.trainLock[1]) {
        if (now >= nextTrainLock_) {
            nextTrainLock_ = now + 2.0;
            for (int who = 0; who < 2; ++who) {
                if (st_.trainLock[who] && trainField_[who]) applyTraining(who);
            }
        }
    }
    if ((st_.lockWallet || st_.lockBuckMe) && now >= nextWalletLock_ && walletSupported()) {
        nextWalletLock_ = now + 2.0;
        int64_t c = 0, s = 0, bk = 0, tot = 0;
        readBalances(&c, &s, &bk, &tot);
        if (st_.lockWallet && c >= 0 && c < st_.lockWalletAmt) walletAddExact(st_.lockWalletAmt - c);
        if (st_.lockBuckMe && bk >= 0 && bk < st_.lockBuckMeAmt) buckMeDeposit(st_.lockBuckMeAmt - bk);
    }
}

void StoryStats::tick(double now) {
    tickLocks(now);
}

}  // namespace vf
