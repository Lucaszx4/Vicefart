#include "drivetrain_lite.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <windows.h>
#include "game_helpers.h"
#include "main.h"

namespace vf {

namespace {

constexpr float kRpmPerRad = 9.549296586f;
constexpr uint32_t kEntityResolveRva = 0x007BA630u;
constexpr uint32_t kVehicleResolveRva = 0x00D35050u;
constexpr uint32_t kCheckExcludeRva = 0x00575280u;
constexpr uint32_t kTransCompRva = 0x05056860u;
constexpr uint32_t kEngCompRva = 0x050572A0u;
constexpr uint32_t kCtrlCompRva = 0x04EC2D10u;
constexpr uint32_t kPedalWriteRva = 0x05299A50u;

inline bool validPtr(uintptr_t p) { return p >= 0x10000 && p < 0x800000000000ull && !(p & 7); }

struct Handoff {
    volatile LONG64 owner;
    uint64_t box;
    uint32_t ecs, magic;
    int lo, hi, count, first, reverse;
    float final;
};
constexpr uint32_t kHandoffMagic = 0x44525654u;

Handoff* getHandoff() {
    static Handoff* blk = []() -> Handoff* {
        wchar_t nm[64];
        std::swprintf(nm, 64, L"Local\\Vicefart.Drivetrain.%lu", GetCurrentProcessId());
        HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Handoff), nm);
        return h ? static_cast<Handoff*>(MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Handoff))) : nullptr;
    }();
    return blk;
}

LONG64 selfTag() { static const char tag = 0; return LONG64(reinterpret_cast<uintptr_t>(&tag)); }

uintptr_t compAt(uintptr_t img, uint32_t rva, uint32_t ecs) {
    __try { return reinterpret_cast<uintptr_t(*)(uint32_t)>(img + rva)(ecs); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

bool checkLayoutBytes(uintptr_t img) {
    const uint8_t acc[] = {0x89, 0xC8, 0x25, 0, 0, 0x3E, 0, 0x3D, 0, 0, 4, 0, 0x75, 0x3A, 0x81, 0xE1};
    const uint8_t chn[] = {0x48, 0x83, 0xEC, 0x38, 0x8B, 0x44, 0x24, 0x60, 0x4D, 0x8B, 0x10, 0x4C, 0x8D, 0x44, 0x24, 0x30};
    __try {
        return std::memcmp(reinterpret_cast<const void*>(img + kCheckExcludeRva), acc, 13) == 0 &&
               std::memcmp(reinterpret_cast<const void*>(img + kTransCompRva), acc, 16) == 0 &&
               std::memcmp(reinterpret_cast<const void*>(img + kEngCompRva), acc, 16) == 0 &&
               std::memcmp(reinterpret_cast<const void*>(img + kCtrlCompRva), acc, 16) == 0 &&
               std::memcmp(reinterpret_cast<const void*>(img + kPedalWriteRva), chn, 16) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool resolveVehEcs(uintptr_t img, const Vehicle& v, uint32_t* outEcs) {
    alignas(16) uint64_t guid[2] = {v.a, v.b};
    __try {
        uintptr_t ent = reinterpret_cast<uintptr_t(__fastcall*)(const void*)>(img + kEntityResolveRva)(guid);
        if (!ent) ent = reinterpret_cast<uintptr_t(__fastcall*)(const void*)>(img + kVehicleResolveRva)(guid);
        if (!ent) return false;
        uint32_t ecs = *reinterpret_cast<const uint32_t*>(ent + 0x9C);
        if (!ecs) return false;
        *outEcs = ecs;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void writePedal(uintptr_t img, uintptr_t ctrl, uint64_t action, float val) {
    float pair[2] = {val, 0.0f};
    __try {
        reinterpret_cast<int64_t(*)(uintptr_t, uint64_t, const float*, int, int)>(img + kPedalWriteRva)(ctrl, action, pair, 1, 55);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool applyGearboxSafe(uintptr_t img, uintptr_t box, uintptr_t ctrl, int phys, int count,
                      float stockFinal, float mul, bool neutral) {
    __try {
        if (neutral) {
            *reinterpret_cast<float*>(box + 0x58) = *reinterpret_cast<float*>(box + 0x60) = 0.0f;
            *reinterpret_cast<uint8_t*>(box + 0x6C) = 1;
            writePedal(img, ctrl, 0xEA0151DC00000000ull, 0.0f);
            return true;
        }
        if (phys < 0 || phys >= count) return false;
        uintptr_t ratios = *reinterpret_cast<const uintptr_t*>(box + 0x28);
        if (!validPtr(ratios)) return false;
        *reinterpret_cast<int*>(box + 0xDC) = phys;
        *reinterpret_cast<int*>(box + 0xD8) = phys;
        *reinterpret_cast<int*>(box + 0xC4) = phys;
        *reinterpret_cast<int*>(box + 0xCC) = phys;
        *reinterpret_cast<float*>(box + 0x70) = 0.0f;
        float fd = stockFinal * mul;
        *reinterpret_cast<float*>(box + 0x78) = fd;
        float eff = *reinterpret_cast<const float*>(ratios + 4 * phys) * fd;
        if (std::isfinite(eff) && std::fabs(eff) > 0.0001f && std::fabs(eff) < 1000.0f) {
            *reinterpret_cast<float*>(box + 0x84) = eff;
        }
        *reinterpret_cast<float*>(box + 0x58) = *reinterpret_cast<float*>(box + 0x60) = 1.0f;
        *reinterpret_cast<uint8_t*>(box + 0x6C) = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

DrivetrainLite::DrivetrainLite(ConfigManager& cfg, UiRenderer& ui) : cfg_(cfg), ui_(ui) {}

const std::vector<std::string>& DrivetrainLite::keyPresetNames() {
    static const std::vector<std::string> v = {"E / Q", "Numpad 9 / 7", "R / F", "Num + / -"};
    return v;
}

std::string DrivetrainLite::statusText() const { return status_; }

bool DrivetrainLite::layoutOk() {
    if (layoutState_ != 0) return layoutState_ > 0;
    if (!game::isBuild1021()) { layoutState_ = -1; status_ = "N/A (1.0.2.1 only)"; return false; }
    image_ = game::gameBase();
    layoutState_ = checkLayoutBytes(image_) ? 1 : -1;
    if (layoutState_ < 0) status_ = "Sig mismatch / mod conflict";
    return layoutState_ > 0;
}

void DrivetrainLite::holdStock() {
    Handoff* h = getHandoff();
    if (!h) return;
    InterlockedExchange64(&h->owner, 0);
    h->box = box_; h->ecs = ecs_; h->magic = kHandoffMagic;
    h->lo = stockLo_; h->hi = stockHi_; h->final = stockFinal_;
    h->count = count_; h->first = first_; h->reverse = reverse_;
    InterlockedExchange64(&h->owner, selfTag());
}

void DrivetrainLite::letGoStock() {
    Handoff* h = getHandoff();
    if (h && h->box == box_) InterlockedCompareExchange64(&h->owner, 0, selfTag());
}

void DrivetrainLite::restoreGearbox() {
    if (!touched_ || !box_ || !image_) return;
    __try {
        if (compAt(image_, kTransCompRva, ecs_) + 0x10 == box_) {
            *reinterpret_cast<int*>(box_ + 0xDC) = stockLo_;
            *reinterpret_cast<int*>(box_ + 0xD8) = stockHi_;
            *reinterpret_cast<float*>(box_ + 0x78) = stockFinal_;
            *reinterpret_cast<float*>(box_ + 0x58) = *reinterpret_cast<float*>(box_ + 0x60) = 1.0f;
            *reinterpret_cast<uint8_t*>(box_ + 0x6C) = 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    touched_ = false;
    neutral_ = false;
    letGoStock();
}

bool DrivetrainLite::inspectCurrent(const Vehicle& v) {
    uint32_t ecs = 0;
    if (!resolveVehEcs(image_, v, &ecs) || compAt(image_, kCheckExcludeRva, ecs)) return false;
    uintptr_t trans = compAt(image_, kTransCompRva, ecs);
    uintptr_t engComp = compAt(image_, kEngCompRva, ecs);
    uintptr_t ctrl = compAt(image_, kCtrlCompRva, ecs);
    if (!validPtr(trans) || !validPtr(engComp) || !validPtr(ctrl)) return false;
    __try {
        uintptr_t eng = *reinterpret_cast<const uintptr_t*>(engComp + 0xF0);
        if (!validPtr(eng)) return false;
        uintptr_t t = trans + 0x10;
        int cnt = *reinterpret_cast<const int*>(t + 0xD4);
        int fst = *reinterpret_cast<const int*>(t + 0xE8);
        int rev = *reinterpret_cast<const int*>(t + 0xE4);
        if (cnt < 1 || cnt > 16 || fst < 0 || fst >= cnt || rev < -1 || rev >= fst) return false;
        bool newCar = (box_ != t || ecs_ != ecs);
        if (newCar) {
            restoreGearbox();
            box_ = t; ecs_ = ecs; engine_ = eng; control_ = ctrl;
            count_ = cnt; first_ = fst; reverse_ = rev;
            cvt_ = (*reinterpret_cast<const uint8_t*>(t + 0xF5) != 0);
            stockLo_ = *reinterpret_cast<const int*>(t + 0xDC);
            stockHi_ = *reinterpret_cast<const int*>(t + 0xD8);
            stockFinal_ = *reinterpret_cast<const float*>(t + 0x78);
            // Adopt handoff if reloaded mid-drive
            if (Handoff* h = getHandoff(); h && h->magic == kHandoffMagic && h->box == box_ && h->owner != selfTag()) {
                stockLo_ = h->lo; stockHi_ = h->hi; stockFinal_ = h->final;
                touched_ = true;
            }
            int now = *reinterpret_cast<const int*>(t + 0xC4);
            wantedGear_ = (now == rev) ? -1 : (now - fst + 1);
            if (wantedGear_ == 0) wantedGear_ = 1;
        }
        int now = *reinterpret_cast<const int*>(t + 0xC4);
        curGear_ = (now == reverse_) ? -1 : (now - first_ + 1);
        rpm_ = *reinterpret_cast<const float*>(eng + 0x34) * kRpmPerRad;
        idleRpm_ = *reinterpret_cast<const float*>(eng + 0x74) * kRpmPerRad;
        redlineRpm_ = *reinterpret_cast<const float*>(eng + 0x70) * kRpmPerRad;
        if (!std::isfinite(rpm_) || rpm_ < 0.0f) rpm_ = 0.0f;
        if (!std::isfinite(redlineRpm_) || redlineRpm_ < 1000.0f) redlineRpm_ = 7000.0f;
        if (!std::isfinite(idleRpm_) || idleRpm_ < 300.0f) idleRpm_ = 850.0f;
        return std::isfinite(stockFinal_) && stockFinal_ > 0.001f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void DrivetrainLite::shiftUp() {
    if (!validCar_ || cvt_) return;
    int top = count_ - first_;
    if (neutral_) { neutral_ = false; wantedGear_ = 1; return; }
    if (wantedGear_ < 0) wantedGear_ = 1;
    else if (wantedGear_ < top) ++wantedGear_;
}

void DrivetrainLite::shiftDown() {
    if (!validCar_ || cvt_) return;
    if (neutral_) { neutral_ = false; wantedGear_ = (reverse_ >= 0) ? -1 : 1; return; }
    if (wantedGear_ > 1) --wantedGear_;
    else if (wantedGear_ == 1 && reverse_ >= 0) wantedGear_ = -1;
}

void DrivetrainLite::toggleNeutral() {
    if (!validCar_) return;
    neutral_ = !neutral_;
}

void DrivetrainLite::turnOffAll() {
    restoreGearbox();
    st_.enabled = false;
    st_.manualMode = false;
    validCar_ = false;
    status_ = "Off";
}

void DrivetrainLite::onUnload() {
    restoreGearbox();
}

void DrivetrainLite::tick(float /*dt*/, bool menuOpen) {
    if (!st_.enabled) {
        if (touched_) restoreGearbox();
        validCar_ = false;
        return;
    }
    if (!layoutOk()) { validCar_ = false; return; }
    Vehicle v = game::currentVehicle();
    if (!game::exists(v) || !game::isDriver()) {
        if (touched_) restoreGearbox();
        validCar_ = false;
        status_ = "Enter a vehicle (driver)";
        return;
    }
    if (!inspectCurrent(v)) {
        validCar_ = false;
        status_ = "Vehicle unsupported";
        return;
    }
    validCar_ = true;
    veh_ = v;
    status_ = cvt_ ? "CVT / Single-speed (Telemetry)" : (st_.manualMode ? "Manual Active" : "Auto Telemetry");

    // Hotkeys when menu closed & not typing
    if (!menuOpen && !ui_.isTypingSearch()) {
        static const int kUp[4] = {'E', VK_NUMPAD9, 'R', VK_ADD};
        static const int kDn[4] = {'Q', VK_NUMPAD7, 'F', VK_SUBTRACT};
        int p = std::clamp(st_.keyPreset, 0, 3);
        bool up = (GetAsyncKeyState(kUp[p]) & 0x8000) != 0;
        bool dn = (GetAsyncKeyState(kDn[p]) & 0x8000) != 0;
        bool n = (GetAsyncKeyState('N') & 0x8000) != 0;
        bool m = (GetAsyncKeyState(VK_DIVIDE) & 0x8000) != 0;
        if (m && !prevMode_) {
            st_.manualMode = !st_.manualMode;
            ui_.pushToast("Drivetrain", st_.manualMode ? "Manual Mode ON" : "Auto Mode", ToastKind::Info, 1.8f);
        }
        if (st_.manualMode) {
            if (up && !prevUp_) shiftUp();
            if (dn && !prevDn_) shiftDown();
            if (n && !prevN_) toggleNeutral();
        }
        prevUp_ = up; prevDn_ = dn; prevN_ = n; prevMode_ = m;
    }

    if (!st_.manualMode || cvt_ || count_ <= 1) {
        if (touched_) restoreGearbox();
        return;
    }

    float mul = std::clamp(st_.finalDriveMul, 0.70f, 1.40f);
    if (st_.rangeSplitter) {
        if (st_.lowRange) mul *= 1.38f;
        if (st_.splitHigh) mul *= 0.88f;
    }

    if (!touched_) holdStock();
    touched_ = true;
    int phys = (wantedGear_ < 0) ? reverse_ : (first_ + wantedGear_ - 1);
    if (!applyGearboxSafe(image_, box_, control_, phys, count_, stockFinal_, mul, neutral_)) {
        validCar_ = false;
    }
}

void DrivetrainLite::render(bool cleanMode) {
    if (cleanMode || !st_.enabled || !st_.showTachHud || !validCar_) return;
    const Theme& t = cfg_.theme();
    const float sc = cfg_.cfg().scale;
    const float pw = 0.145f * sc, ph = 0.064f * sc;
    const float px = 0.5f - pw * 0.5f;
    const float py = 1.0f - ph - 0.025f;

    float frac = std::clamp(rpm_ / std::max(1000.0f, redlineRpm_), 0.0f, 1.0f);
    uint32_t barCol = frac > 0.88f ? 0xFF3E55FFu : (frac > 0.72f ? 0xFFD166FFu : t.accent2);

    drawRect(px, py, pw, ph, ColorUtil::withAlpha(t.panelBg, 0.90f));
    drawRect(px, py, pw, 0.0022f, ColorUtil::withAlpha(t.border, 0.9f));
    // RPM bar
    const float bx = px + 0.008f, bw = pw - 0.016f, by = py + ph - 0.013f * sc, bh = 0.007f * sc;
    drawRect(bx, by, bw, bh, 0x1A1E30FFu);
    drawRect(bx, by, bw * frac, bh, barCol);

    char gear[8];
    if (neutral_) std::snprintf(gear, sizeof(gear), "N");
    else if (curGear_ < 0) std::snprintf(gear, sizeof(gear), "R");
    else std::snprintf(gear, sizeof(gear), "%d", curGear_);

    char rpmBuf[32];
    std::snprintf(rpmBuf, sizeof(rpmBuf), "%.0f RPM  %s", rpm_, st_.manualMode ? "MAN" : "AUTO");
    drawTextFont(gear, px + 0.020f * sc, py + 0.006f * sc, 0.032f * sc, barCol, 1, 1);
    drawTextFont(rpmBuf, px + pw - 0.010f * sc, py + 0.014f * sc, 0.0115f * sc, t.text, 2, 2);
}

}  // namespace vf
