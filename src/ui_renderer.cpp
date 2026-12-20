#include "ui_renderer.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <tlhelp32.h>
#include "game_helpers.h"
#include "main.h"
#include "ui_draw.h"

namespace vf {

namespace {

// ---- Reload-safe WndProc mouse-input guard (stops Vodka/game camera from turning while menu open) ----
struct MouseGuardFwd {
    uint64_t fn;              // 0 on unload -> passes straight through to orig
    uint64_t orig;
    uint64_t callWindowProc;
    uint64_t pad;
    uint8_t code[64];
};
constexpr wchar_t kMouseGuardProp[] = L"Vicefart.MouseGuard.WndProc.1";

std::atomic<bool> g_mgBlock{false};
std::atomic<bool> g_mgAteL{false};
std::atomic<bool> g_mgAteR{false};
std::atomic<bool> g_mgAteM{false};
std::atomic<bool> g_mgAteX{false};
std::atomic<int>  g_mgWheel{0};
std::atomic<bool> g_mgLDown{false};
std::atomic<LONG> g_rawDx{0};
std::atomic<LONG> g_rawDy{0};
std::atomic<bool> g_riHooked{false};
std::atomic<HWND> g_mgWnd{nullptr};
std::vector<std::pair<HWND, MouseGuardFwd*>> g_mgList;

// ---- Reload-safe IAT wrapper for user32!GetRawInputData (stops Vodka's vodka-raw-mouse thread!) ----
constexpr uint64_t kRiMagic = 0x3152414645434956ull;  // "VICEFAR1"
constexpr wchar_t  kRiEnvName[] = L"VICEFART_RAWINPUT_GUARD_1";

struct RawInputFwd {
    uint64_t magic;
    volatile LONG64 fn;      // 0 when unloaded -> jumps straight to orig
    uint64_t orig;
    uint8_t code[64];
};
RawInputFwd* g_riStub = nullptr;

RawInputFwd* riFindExisting() {
    wchar_t buf[40] = {};
    if (!GetEnvironmentVariableW(kRiEnvName, buf, 40)) return nullptr;
    uintptr_t a = uintptr_t(_wcstoui64(buf, nullptr, 16));
    if (a < 0x10000) return nullptr;
    __try {
        auto* f = reinterpret_cast<RawInputFwd*>(a);
        if (f->magic == kRiMagic && f->orig > 0x10000) return f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    return nullptr;
}

RawInputFwd* riMakeStub(uint64_t origFn) {
    auto* f = static_cast<RawInputFwd*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!f) return nullptr;
    f->magic = kRiMagic;
    f->fn = 0;
    f->orig = origFn;
    uint8_t* p = f->code;
    // mov rax, [abs &f->fn]; test rax, rax; jz +2; jmp rax; mov rax, [abs &f->orig]; jmp rax
    *p++ = 0x48; *p++ = 0xA1;
    uintptr_t fnPtr = reinterpret_cast<uintptr_t>(&f->fn);
    uintptr_t orPtr = reinterpret_cast<uintptr_t>(&f->orig);
    std::memcpy(p, &fnPtr, 8); p += 8;
    *p++ = 0x48; *p++ = 0x85; *p++ = 0xC0;
    *p++ = 0x74; *p++ = 0x02;
    *p++ = 0xFF; *p++ = 0xE0;
    *p++ = 0x48; *p++ = 0xA1;
    std::memcpy(p, &orPtr, 8); p += 8;
    *p++ = 0xFF; *p++ = 0xE0;
    FlushInstructionCache(GetCurrentProcess(), f, 4096);
    wchar_t addrBuf[32] = {};
    swprintf_s(addrBuf, L"%llX", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(f)));
    SetEnvironmentVariableW(kRiEnvName, addrBuf);
    return f;
}

UINT WINAPI rawInputHookProc(HRAWINPUT hRawInput, UINT uiCommand, LPVOID pData, PUINT pcbSize, UINT cbSizeHeader) {
    using Fn = UINT(WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
    Fn orig = g_riStub ? reinterpret_cast<Fn>(g_riStub->orig) : nullptr;
    if (!orig) return UINT(-1);
    UINT ret = orig(hRawInput, uiCommand, pData, pcbSize, cbSizeHeader);
    if (g_mgBlock.load(std::memory_order_relaxed) &&
        uiCommand == RID_INPUT && pData != nullptr && ret != UINT(-1) &&
        ret >= sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE)) {
        auto* ri = static_cast<RAWINPUT*>(pData);
        if (ri->header.dwType == RIM_TYPEMOUSE) {
            const RAWMOUSE& rm = ri->data.mouse;
            if ((rm.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
                if (rm.lLastX != 0) g_rawDx.fetch_add(rm.lLastX, std::memory_order_relaxed);
                if (rm.lLastY != 0) g_rawDy.fetch_add(rm.lLastY, std::memory_order_relaxed);
            }
            if (rm.usButtonFlags & RI_MOUSE_LEFT_BUTTON_DOWN) g_mgLDown.store(true, std::memory_order_relaxed);
            if (rm.usButtonFlags & RI_MOUSE_LEFT_BUTTON_UP)   g_mgLDown.store(false, std::memory_order_relaxed);
            if (rm.usButtonFlags & RI_MOUSE_WHEEL) {
                short d = static_cast<short>(rm.usButtonData);
                g_mgWheel.fetch_add(int(d), std::memory_order_relaxed);
            }
            // Scrub packet handed back to Vodka's vodka-raw-mouse thread so camera stays 100% frozen.
            ri->data.mouse.lLastX = 0;
            ri->data.mouse.lLastY = 0;
            ri->data.mouse.usButtonFlags = 0;
            ri->data.mouse.usButtonData = 0;
            ri->data.mouse.ulRawButtons = 0;
        }
    }
    return ret;
}

bool riPatchableModule(const wchar_t* path, HMODULE mod) {
    if (mod == GetModuleHandleW(nullptr)) return true;
    static wchar_t exeDir[MAX_PATH] = L"";
    if (!exeDir[0]) {
        GetModuleFileNameW(nullptr, exeDir, MAX_PATH);
        if (wchar_t* slash = wcsrchr(exeDir, L'\\')) slash[1] = 0;
    }
    size_t el = wcslen(exeDir);
    if (!el || _wcsnicmp(path, exeDir, el) != 0) return false;
    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    if (_wcsnicmp(name, L"xinput", 6) == 0 || _wcsicmp(name, L"ViceHook.dll") == 0 || _wcsicmp(name, L"SDL3.dll") == 0) {
        return false;
    }
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&riPatchableModule), &self);
    return mod != self;
}

int riPatchIatInModule(HMODULE mod) {
    auto* base = reinterpret_cast<uint8_t*>(mod);
    int patched = 0;
    __try {
        auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
        auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return 0;
        const DWORD sz = nt->OptionalHeader.SizeOfImage;
        const auto& impDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (!impDir.VirtualAddress || impDir.VirtualAddress >= sz) return 0;
        auto* d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + impDir.VirtualAddress);
        for (; d->Name && d->FirstThunk; ++d) {
            if (d->Name >= sz || d->FirstThunk >= sz) continue;
            const char* dllName = reinterpret_cast<const char*>(base + d->Name);
            if (_stricmp(dllName, "user32.dll") != 0 && _strnicmp(dllName, "api-ms-win-core-user", 20) != 0 &&
                _strnicmp(dllName, "ext-ms-win-ntuser", 17) != 0) {
                continue;
            }
            const DWORD oft = d->OriginalFirstThunk;
            if (!oft || oft >= sz) continue;
            auto* names = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + oft);
            auto* iat = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + d->FirstThunk);
            for (size_t i = 0; names[i].u1.AddressOfData && i < 4096; ++i) {
                if (IMAGE_SNAP_BY_ORDINAL64(names[i].u1.Ordinal)) continue;
                if (names[i].u1.AddressOfData >= sz) continue;
                const char* fn = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names[i].u1.AddressOfData)->Name;
                if (std::strcmp(fn, "GetRawInputData") != 0) continue;
                void** slot = reinterpret_cast<void**>(&iat[i].u1.Function);
                if (!g_riStub) {
                    g_riStub = riFindExisting();
                    if (!g_riStub) {
                        uint64_t realFn = reinterpret_cast<uint64_t>(*slot);
                        if (!realFn) realFn = reinterpret_cast<uint64_t>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetRawInputData"));
                        g_riStub = riMakeStub(realFn);
                    }
                    if (!g_riStub) return 0;
                }
                InterlockedExchange64(&g_riStub->fn, reinterpret_cast<LONG64>(&rawInputHookProc));
                if (*slot != g_riStub->code) {
                    DWORD oldProt = 0;
                    if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
                        *slot = g_riStub->code;
                        VirtualProtect(slot, sizeof(void*), oldProt, &oldProt);
                        ++patched;
                    }
                } else {
                    ++patched;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return patched;
    }
    return patched;
}

void riAttachAll() {
    if (g_riHooked.load(std::memory_order_relaxed)) return;
    static double nextTry = 0.0;
    double now = double(GetTickCount64()) * 0.001;
    if (now < nextTry) return;
    nextTry = now + 2.0;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    int total = 0;
    for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me)) {
        if (riPatchableModule(me.szExePath, me.hModule)) {
            total += riPatchIatInModule(me.hModule);
        }
    }
    CloseHandle(snap);
    if (total > 0 && g_riStub) {
        g_riHooked.store(true, std::memory_order_release);
        char msg[160];
        std::snprintf(msg, sizeof(msg),
                      "[Vicefart] Raw mouse guard hooked GetRawInputData in %d module(s) (freezes camera while menu is open).",
                      total);
        logLine(msg);
    }
}

void riDetachAll() {
    g_mgBlock.store(false, std::memory_order_release);
    if (g_riStub) {
        InterlockedExchange64(&g_riStub->fn, 0);
    }
    g_riHooked.store(false, std::memory_order_release);
}

MouseGuardFwd* mgFind(HWND h) {
    for (auto& kv : g_mgList) if (kv.first == h) return kv.second;
    return nullptr;
}

void mgPut64(uint8_t*& p, uint64_t v) { std::memcpy(p, &v, 8); p += 8; }
void mgPut(uint8_t*& p, std::initializer_list<uint8_t> b) { for (uint8_t x : b) *p++ = x; }

MouseGuardFwd* mgMakeStub() {
    auto* f = static_cast<MouseGuardFwd*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!f) return nullptr;
    f->fn = 0;
    f->callWindowProc = reinterpret_cast<uint64_t>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "CallWindowProcW"));
    uint8_t* p = f->code;
    mgPut(p, {0x48, 0xA1}); mgPut64(p, reinterpret_cast<uint64_t>(&f->fn));
    mgPut(p, {0x48, 0x85, 0xC0});
    mgPut(p, {0x74, 0x02});
    mgPut(p, {0xFF, 0xE0});
    mgPut(p, {0x48, 0x83, 0xEC, 0x38});
    mgPut(p, {0x4C, 0x89, 0x4C, 0x24, 0x20});
    mgPut(p, {0x4D, 0x89, 0xC1});
    mgPut(p, {0x49, 0x89, 0xD0});
    mgPut(p, {0x48, 0x89, 0xCA});
    mgPut(p, {0x48, 0xA1}); mgPut64(p, reinterpret_cast<uint64_t>(&f->orig));
    mgPut(p, {0x48, 0x89, 0xC1});
    mgPut(p, {0x48, 0xA1}); mgPut64(p, reinterpret_cast<uint64_t>(&f->callWindowProc));
    mgPut(p, {0xFF, 0xD0});
    mgPut(p, {0x48, 0x83, 0xC4, 0x38});
    mgPut(p, {0xC3});
    FlushInstructionCache(GetCurrentProcess(), f, 4096);
    return f;
}

LRESULT CALLBACK mouseGuardProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    MouseGuardFwd* f = static_cast<MouseGuardFwd*>(GetPropW(h, kMouseGuardProp));
    const bool block = g_mgBlock.load(std::memory_order_relaxed);
    switch (m) {
    case WM_INPUT:
        if (block) {
            RAWINPUT ri{};
            UINT sz = sizeof(ri);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &ri, &sz, sizeof(RAWINPUTHEADER)) != UINT(-1) &&
                ri.header.dwType == RIM_TYPEMOUSE) {
                // Avoid double-counting when the GetRawInputData IAT hook is already capturing raw deltas/buttons/wheel.
                if (!g_riHooked.load(std::memory_order_relaxed)) {
                    if ((ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
                        if (ri.data.mouse.lLastX != 0) g_rawDx.fetch_add(ri.data.mouse.lLastX, std::memory_order_relaxed);
                        if (ri.data.mouse.lLastY != 0) g_rawDy.fetch_add(ri.data.mouse.lLastY, std::memory_order_relaxed);
                    }
                    if (ri.data.mouse.usButtonFlags & RI_MOUSE_LEFT_BUTTON_DOWN) g_mgLDown.store(true, std::memory_order_relaxed);
                    if (ri.data.mouse.usButtonFlags & RI_MOUSE_LEFT_BUTTON_UP)   g_mgLDown.store(false, std::memory_order_relaxed);
                    if (ri.data.mouse.usButtonFlags & RI_MOUSE_WHEEL) {
                        short d = static_cast<short>(ri.data.mouse.usButtonData);
                        g_mgWheel.fetch_add(int(d), std::memory_order_relaxed);
                    }
                }
                return DefWindowProcW(h, m, wp, lp);  // Frees raw input packet without sending to game
            }
        }
        break;
    case WM_MOUSEMOVE:
        if (block) return 0;
        break;
    case WM_MOUSEWHEEL:
        if (block) {
            g_mgWheel.fetch_add(int(static_cast<short>(HIWORD(wp))), std::memory_order_relaxed);
            return 0;
        }
        break;
    case WM_MOUSEHWHEEL:
        if (block) return 0;
        break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        if (block) { g_mgLDown.store(true, std::memory_order_relaxed); g_mgAteL.store(true, std::memory_order_relaxed); return 0; }
        break;
    case WM_LBUTTONUP:
        if (g_mgAteL.exchange(false, std::memory_order_relaxed)) { g_mgLDown.store(false, std::memory_order_relaxed); return 0; }
        break;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
        if (block) { g_mgAteR.store(true, std::memory_order_relaxed); return 0; }
        break;
    case WM_RBUTTONUP:
        if (g_mgAteR.exchange(false, std::memory_order_relaxed)) return 0;
        break;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK:
        if (block) { g_mgAteM.store(true, std::memory_order_relaxed); return 0; }
        break;
    case WM_MBUTTONUP:
        if (g_mgAteM.exchange(false, std::memory_order_relaxed)) return 0;
        break;
    case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK:
        if (block) { g_mgAteX.store(true, std::memory_order_relaxed); return 0; }
        break;
    case WM_XBUTTONUP:
        if (g_mgAteX.exchange(false, std::memory_order_relaxed)) return 0;
        break;
    default: break;
    }
    return f ? CallWindowProcW(reinterpret_cast<WNDPROC>(f->orig), h, m, wp, lp) : DefWindowProcW(h, m, wp, lp);
}

void mgAttach(HWND w) {
    if (!w || mgFind(w)) return;
    MouseGuardFwd* f = static_cast<MouseGuardFwd*>(GetPropW(w, kMouseGuardProp));
    if (!f) {
        f = mgMakeStub();
        if (!f || !f->callWindowProc) return;
        LONG_PTR was = SetWindowLongPtrW(w, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(f->code));
        if (!was) return;
        f->orig = static_cast<uint64_t>(was);
        SetPropW(w, kMouseGuardProp, f);
        logLine("[Vicefart] Mouse input guard attached to game window (blocks camera look while menu is open).");
    }
    g_mgList.emplace_back(w, f);
    InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&f->fn), reinterpret_cast<LONG64>(&mouseGuardProc));
}

void mgDetachAll() {
    g_mgBlock.store(false, std::memory_order_release);
    g_mgLDown.store(false, std::memory_order_release);
    for (auto& kv : g_mgList) {
        if (kv.second) InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&kv.second->fn), 0);
    }
    g_mgList.clear();
}

HWND findForegroundGameWindow() {
    HWND fg = GetForegroundWindow();
    if (!fg) return nullptr;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid != GetCurrentProcessId()) return nullptr;
    return fg;
}

inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline float expSmooth(float cur, float target, float speed, float dt) {
    float k = 1.0f - std::exp(-speed * dt);
    return cur + (target - cur) * clamp01(k);
}
inline float easeOutCubic(float t) {
    float u = 1.0f - clamp01(t);
    return 1.0f - u * u * u;
}
inline bool inRect(float mx, float my, float x, float y, float w, float h) {
    return mx >= x && mx <= x + w && my >= y && my <= y + h;
}

std::string formatCash(int64_t v) {
    if (v < 0) return "--";
    std::string raw = std::to_string(v);
    std::string out;
    int cnt = 0;
    for (int i = int(raw.size()) - 1; i >= 0; --i) {
        if (cnt > 0 && cnt % 3 == 0 && raw[i] != '-') out.push_back(',');
        out.push_back(raw[i]);
        ++cnt;
    }
    std::reverse(out.begin(), out.end());
    return "$" + out;
}

uint32_t glassCol(uint32_t baseRgba, float glassOp, float alpha) {
    float baseA = float(baseRgba & 0xFFu) / 255.0f;
    float finalA = clamp01(baseA * (glassOp / 0.80f) * alpha);
    return (baseRgba & 0xFFFFFF00u) | (uint32_t(finalA * 255.0f) & 0xFFu);
}

std::string trimLabel(const std::string& s, float maxW, float size, int font) {
    if (s.empty() || getTextWidthFont(s.c_str(), size, font) <= maxW) return s;
    std::string out = s;
    while (out.size() > 3 && getTextWidthFont((out + "...").c_str(), size, font) > maxW) {
        out.pop_back();
    }
    return out + "...";
}

}  // namespace

UiRenderer::UiRenderer(ConfigManager& cfg) : cfg_(cfg) {
    initSidebar();
}

void UiRenderer::initSidebar() {
    sidebar_ = {
        {"CORE",    "Player",    "self"},
        {"CORE",    "Wardrobe",  "wardrobe"},
        {"CORE",    "Weapons",   "weapons"},
        {"CORE",    "Vehicles",  "vehicle"},
        {"WORLD",   "Teleport",  "teleport"},
        {"WORLD",   "World",     "world"},
        {"WORLD",   "Spawners",  "peds"},
        {"WORLD",   "NPCs",      "npc"},
        {"WORLD",   "Spooner",   "spooner"},
        {"WORLD",   "Sandbox",   "sandbox"},
        {"UTILITY", "Visuals",   "visuals"},
        {"UTILITY", "Camera",    "freecam"},
        {"UTILITY", "Economy",   "story_stats"},
        {"UTILITY", "Favorites", "favorites"},
        {"UTILITY", "Search",    "search"},
        {"UTILITY", "Themes",    "themes"},
        {"UTILITY", "Settings",  "settings"},
        {"UTILITY", "Credits",   "credits"},
    };
}

void UiRenderer::onUnload() {
    riDetachAll();
    mgDetachAll();
    previews_.clear();
}

void UiRenderer::updateMouseGuard() {
    const bool wantBlock = (open_ || welcomeOpen_ || promptOpen_) &&
                           cfg_.cfg().mouseEnabled && cfg_.cfg().blockMouseCamera;
    if (wantBlock) {
        riAttachAll();
        HWND w = findForegroundGameWindow();
        if (w) {
            g_mgWnd.store(w, std::memory_order_relaxed);
            mgAttach(w);
            g_mgBlock.store(true, std::memory_order_release);
        } else {
            g_mgBlock.store(false, std::memory_order_release);
            g_mgLDown.store(false, std::memory_order_release);
        }
    } else {
        g_mgBlock.store(false, std::memory_order_release);
        g_mgLDown.store(false, std::memory_order_release);
    }
}

uint32_t UiRenderer::currentBlockMask() const {
    if (!open_ && !welcomeOpen_ && !promptOpen_) return 0;
    uint32_t mask = VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV | VH_BLOCK_MOUSE;
    if (cfg_.cfg().mouseEnabled && cfg_.cfg().blockMouseCamera && !g_riHooked.load(std::memory_order_relaxed)) {
        mask |= VH_BLOCK_MOUSE_POINTER;
    }
    return mask;
}

float UiRenderer::textWidthCached(const std::string& s, float size, int font) {
    if (s.empty()) return 0.0f;
    float asp = game::windowAspect();
    if (std::fabs(asp - cachedAspect_) > 0.01f || textWidthCache_.size() > 512) {
        textWidthCache_.clear();
        cachedAspect_ = asp;
    }
    char keyBuf[48];
    std::snprintf(keyBuf, sizeof(keyBuf), "%d|%.4f|", font, size);
    std::string key = std::string(keyBuf) + s;
    auto it = textWidthCache_.find(key);
    if (it != textWidthCache_.end()) return it->second;
    float w = getTextWidthFont(s.c_str(), size, font);
    textWidthCache_.emplace(std::move(key), w);
    return w;
}

void UiRenderer::registerPage(MenuPage page) {
    pages_[page.id] = std::move(page);
}

void UiRenderer::clearPages() {
    pages_.clear();
}

MenuPage* UiRenderer::findPage(const std::string& id) {
    auto it = pages_.find(id);
    return it == pages_.end() ? nullptr : &it->second;
}

void UiRenderer::setRootPage(const std::string& id) {
    rootPageId_ = id;
    navStack_.clear();
    navStack_.push_back(id);
    if (cfg_.cfg().layoutMode == 0 && id == "home" && findPage("self")) {
        navStack_.push_back("self");
    }
    if (MenuPage* p = currentPage()) {
        if (p->onOpen) p->onOpen(*p);
        clampSelection(*p);
    }
}

MenuPage* UiRenderer::currentPage() {
    if (navStack_.empty()) return nullptr;
    if (cfg_.cfg().layoutMode == 0 && navStack_.size() == 1 && navStack_[0] == "home" && findPage("self")) {
        return findPage("self");
    }
    return findPage(navStack_.back());
}

void UiRenderer::switchSection(const std::string& pageId) {
    MenuPage* p = findPage(pageId);
    if (!p) return;
    typingSearch_ = (pageId == "search");
    draggingSliderIdx_ = -1;
    navStack_.clear();
    navStack_.push_back("home");
    navStack_.push_back(pageId);
    if (p->onOpen) p->onOpen(*p);
    clampSelection(*p);
    updateScrollTarget(*p);
    selVisualInit_ = false;
    pageAnim_ = cfg_.cfg().animations ? 0.0f : 1.0f;
}

void UiRenderer::openPage(const std::string& id) {
    MenuPage* p = findPage(id);
    if (!p) return;
    typingSearch_ = false;
    if (cfg_.cfg().layoutMode == 0) {
        for (const auto& s : sidebar_) {
            if (s.pageId == id) { switchSection(id); return; }
        }
    }
    navStack_.push_back(id);
    if (p->onOpen) p->onOpen(*p);
    clampSelection(*p);
    updateScrollTarget(*p);
    selVisualInit_ = false;
    pageAnim_ = cfg_.cfg().animations ? 0.0f : 1.0f;
    if (id == "search") typingSearch_ = true;
}

void UiRenderer::goBack() {
    typingSearch_ = false;
    draggingSliderIdx_ = -1;
    const size_t minDepth = (cfg_.cfg().layoutMode == 0) ? 2 : 1;
    if (navStack_.size() > minDepth) {
        navStack_.pop_back();
        if (MenuPage* p = currentPage()) {
            if (p->onOpen) p->onOpen(*p);
            clampSelection(*p);
            updateScrollTarget(*p);
        }
        selVisualInit_ = false;
        pageAnim_ = cfg_.cfg().animations ? 0.0f : 1.0f;
    } else {
        open_ = false;
    }
}

void UiRenderer::toggleOpen() {
    if (welcomeOpen_) {
        welcomeOpen_ = false;
        open_ = false;
        return;
    }
    open_ = !open_;
    typingSearch_ = false;
    draggingHeader_ = false;
    draggingResize_ = false;
    draggingSliderIdx_ = -1;
    if (open_) {
        if (!cfg_.cfg().welcomeDone) welcomeOpen_ = true;
        if (navStack_.empty()) setRootPage(rootPageId_);
        if (cfg_.cfg().layoutMode == 0 && navStack_.size() == 1 && navStack_[0] == "home") switchSection("self");
        if (MenuPage* p = currentPage()) {
            if (p->onOpen) p->onOpen(*p);
            clampSelection(*p);
            updateScrollTarget(*p);
        }
        selVisualInit_ = false;
    }
}

void UiRenderer::setSearchQuery(const std::string& q) {
    searchQuery_ = q;
    if (onSearchChanged_) onSearchChanged_(searchQuery_);
}

void UiRenderer::requestPageRebuild(const std::string& pageId) {
    if (std::find(pendingRebuilds_.begin(), pendingRebuilds_.end(), pageId) == pendingRebuilds_.end()) {
        pendingRebuilds_.push_back(pageId);
    }
}

void UiRenderer::flushPendingRebuilds() {
    if (pendingRebuilds_.empty()) return;
    std::vector<std::string> todo;
    todo.swap(pendingRebuilds_);
    for (const auto& id : todo) {
        if (MenuPage* p = findPage(id)) {
            int keepSel = p->selected;
            if (p->onOpen) p->onOpen(*p);
            p->selected = keepSel;
            clampSelection(*p);
            updateScrollTarget(*p);
        }
    }
}

void UiRenderer::openTextPrompt(const std::string& title, const std::string& initial,
                                std::function<void(const std::string&)> onSubmit, int maxLen) {
    promptTitle_ = title;
    promptText_ = initial;
    promptCb_ = std::move(onSubmit);
    promptMaxLen_ = std::max(8, std::min(128, maxLen));
    promptOpen_ = true;
    typingSearch_ = false;
}

void UiRenderer::handlePromptKey(DWORD vk) {
    if (vk == VK_ESCAPE) { promptOpen_ = false; promptCb_ = nullptr; return; }
    if (vk == VK_RETURN) {
        auto cb = std::move(promptCb_);
        std::string txt = promptText_;
        promptOpen_ = false;
        promptCb_ = nullptr;
        if (cb) cb(txt);
        return;
    }
    if (vk == VK_BACK) {
        if (!promptText_.empty()) {
            while (!promptText_.empty() && (uint8_t(promptText_.back()) & 0xC0) == 0x80) promptText_.pop_back();
            if (!promptText_.empty()) promptText_.pop_back();
        }
        return;
    }
    if (vk == VK_DELETE) { promptText_.clear(); return; }
    if (vk == 'V' && (GetAsyncKeyState(VK_CONTROL) & 0x8000)) {
        if (OpenClipboard(nullptr)) {
            HANDLE h = GetClipboardData(CF_UNICODETEXT);
            if (h) {
                const wchar_t* w = static_cast<const wchar_t*>(GlobalLock(h));
                if (w) {
                    char utf8[256] = {};
                    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, utf8, int(sizeof(utf8) - 1), nullptr, nullptr);
                    GlobalUnlock(h);
                    if (n > 1) {
                        for (int i = 0; utf8[i] && int(promptText_.size()) < promptMaxLen_; ++i) {
                            if (utf8[i] == '\r' || utf8[i] == '\n' || utf8[i] == '\t') continue;
                            promptText_.push_back(utf8[i]);
                        }
                    }
                }
            }
            CloseClipboard();
        }
        return;
    }
    char buf[16] = {};
    int len = keyToText(vk, buf, int(sizeof(buf) - 1));
    if (len > 0 && len < int(sizeof(buf))) {
        buf[len] = '\0';
        if (int(promptText_.size()) + len <= promptMaxLen_) promptText_.append(buf, size_t(len));
    }
}

void UiRenderer::handleWelcomeKey(DWORD vk) {
    if (vk == VK_LEFT || (cfg_.cfg().navWasd && vk == 'A')) {
        cfg_.cfg().layoutMode = 0;
    } else if (vk == VK_RIGHT || (cfg_.cfg().navWasd && vk == 'D')) {
        cfg_.cfg().layoutMode = 1;
    } else if (vk == 'P' || vk == VK_SPACE) {
        cfg_.cfg().showPreviews = !cfg_.cfg().showPreviews;
    } else if (vk == 'H') {
        cfg_.cfg().showHudPill = !cfg_.cfg().showHudPill;
    } else if (vk == 'M') {
        cfg_.cfg().animations = !cfg_.cfg().animations;
    } else if (vk == VK_RETURN || vk == VK_ESCAPE) {
        cfg_.cfg().welcomeDone = true;
        cfg_.save();
        welcomeOpen_ = false;
        open_ = true;
        if (cfg_.cfg().layoutMode == 0) switchSection("self");
        else setRootPage("home");
        pushToast("Welcome to Vicefart", "Press " + ConfigManager::keyName(cfg_.cfg().openKey) + " anytime to toggle.", ToastKind::Success, 3.6f);
    }
}

void UiRenderer::loadFavorites() {
    favorites_.clear();
    std::ifstream in(cfg_.favoritesPath());
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t bar = line.find('|');
        if (bar == std::string::npos || bar == 0 || bar + 1 >= line.size()) continue;
        favorites_.emplace_back(line.substr(0, bar), line.substr(bar + 1));
    }
}

void UiRenderer::saveFavorites() const {
    std::ofstream out(cfg_.favoritesPath(), std::ios::trunc);
    if (!out) return;
    for (const auto& kv : favorites_) out << kv.first << "|" << kv.second << "\n";
}

bool UiRenderer::isFavorite(const std::string& pageId, const std::string& label) const {
    for (const auto& kv : favorites_) {
        if (kv.first == pageId && kv.second == label) return true;
    }
    return false;
}

void UiRenderer::toggleFavorite(const std::string& pageId, const std::string& label) {
    if (pageId.empty() || label.empty() || pageId == "favorites" || pageId == "search") return;
    for (size_t i = 0; i < favorites_.size(); ++i) {
        if (favorites_[i].first == pageId && favorites_[i].second == label) {
            favorites_.erase(favorites_.begin() + i);
            saveFavorites();
            pushToast("Favorite Removed", label, ToastKind::Info, 2.2f);
            requestPageRebuild("favorites");
            return;
        }
    }
    if (favorites_.size() >= 40) {
        pushToast("Favorites Full", "Max 40 pinned rows.", ToastKind::Warning);
        return;
    }
    favorites_.emplace_back(pageId, label);
    saveFavorites();
    pushToast("Favorite Added", label + " (= to unpin)", ToastKind::Success, 2.2f);
    requestPageRebuild("favorites");
}

void UiRenderer::applyCaptureAffinity() {
    HWND ov = FindWindowW(L"ViceHookOverlay", nullptr);
    if (!ov) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(ov, &pid);
    if (pid != GetCurrentProcessId()) return;
    constexpr DWORD kWdaExclude = 0x00000011u;
    SetWindowDisplayAffinity(ov, cfg_.cfg().hideFromCapture ? kWdaExclude : 0u);
}

void UiRenderer::pushToast(const std::string& title, const std::string& body,
                           ToastKind kind, float duration) {
    std::lock_guard<std::mutex> lk(toastMtx_);
    Toast t;
    t.title = title; t.body = body; t.kind = kind; t.duration = duration;
    toasts_.push_back(std::move(t));
    if (toasts_.size() > 5) toasts_.erase(toasts_.begin());
}

void UiRenderer::enqueueKeyEvent(DWORD key, bool isDown, bool isRepeat) {
    std::lock_guard<std::mutex> lk(keyMtx_);
    if (pendingKeys_.size() < 64) pendingKeys_.push_back({key, isDown, isRepeat});
}

int UiRenderer::activeToggleCount() const {
    int cnt = 0;
    for (const auto& kv : pages_) {
        for (const auto& it : kv.second.items) {
            if (it.kind == ItemKind::Toggle && it.boolVal && *it.boolVal) ++cnt;
        }
    }
    return cnt;
}

std::string UiRenderer::activeSidebarPageId() const {
    for (size_t i = navStack_.size(); i-- > 0;) {
        for (const auto& s : sidebar_) {
            if (s.pageId == navStack_[i]) return s.pageId;
        }
    }
    return navStack_.size() >= 2 ? navStack_[1] : (navStack_.empty() ? "" : navStack_[0]);
}

std::string UiRenderer::activeSidebarGroup() const {
    std::string pid = activeSidebarPageId();
    for (const auto& s : sidebar_) {
        if (s.pageId == pid) return s.group;
    }
    return "MENU";
}

std::string UiRenderer::breadcrumbText() const {
    std::string out;
    for (size_t i = 0; i < navStack_.size(); ++i) {
        if (cfg_.cfg().layoutMode == 0 && i == 0 && navStack_[i] == "home" && navStack_.size() > 1) continue;
        auto it = pages_.find(navStack_[i]);
        if (it == pages_.end()) continue;
        if (!out.empty()) out += " / ";
        out += it->second.title;
    }
    return out;
}

void UiRenderer::clampSelection(MenuPage& p) {
    if (p.items.empty()) { p.selected = 0; return; }
    p.selected = std::clamp(p.selected, 0, int(p.items.size()) - 1);
    if (p.items[p.selected].kind == ItemKind::Divider) {
        for (int i = 0; i < int(p.items.size()); ++i) {
            if (p.items[i].kind != ItemKind::Divider) { p.selected = i; break; }
        }
    }
}

void UiRenderer::updateScrollTarget(MenuPage& p) {
    int vis = std::max(4, cfg_.cfg().visibleRows);
    int total = int(p.items.size());
    if (total <= vis) { p.targetScroll = 0.0f; return; }
    float minS = float(p.selected - vis + 2);
    float maxS = float(p.selected - 1);
    if (p.targetScroll < minS) p.targetScroll = minS;
    if (p.targetScroll > maxS) p.targetScroll = maxS;
    p.targetScroll = std::clamp(p.targetScroll, 0.0f, float(total - vis));
}

void UiRenderer::handleCycleSection(int delta) {
    if (sidebar_.empty()) return;
    std::string cur = activeSidebarPageId();
    int idx = 0;
    for (int i = 0; i < int(sidebar_.size()); ++i) {
        if (sidebar_[i].pageId == cur) { idx = i; break; }
    }
    int n = int(sidebar_.size());
    idx = (idx + delta + n) % n;
    switchSection(sidebar_[idx].pageId);
}

void UiRenderer::handleNavUp() {
    MenuPage* p = currentPage();
    if (!p || p->items.empty()) return;
    int n = int(p->items.size());
    int cur = p->selected;
    for (int step = 1; step <= n; ++step) {
        int next = (cur - step + n) % n;
        if (p->items[next].kind != ItemKind::Divider) { p->selected = next; break; }
    }
    updateScrollTarget(*p);
    if (p->items[p->selected].kind != ItemKind::Search) typingSearch_ = false;
}

void UiRenderer::handleNavDown() {
    MenuPage* p = currentPage();
    if (!p || p->items.empty()) return;
    int n = int(p->items.size());
    int cur = p->selected;
    for (int step = 1; step <= n; ++step) {
        int next = (cur + step) % n;
        if (p->items[next].kind != ItemKind::Divider) { p->selected = next; break; }
    }
    updateScrollTarget(*p);
    if (p->items[p->selected].kind != ItemKind::Search) typingSearch_ = false;
}

void UiRenderer::handleNavLeft(bool fast) {
    MenuPage* p = currentPage();
    if (!p || p->items.empty()) return;
    MenuItem& it = p->items[p->selected];
    int mult = fast ? 5 : 1;
    if (it.kind == ItemKind::IntSlider && it.intVal) {
        int v = std::clamp(*it.intVal - it.intStep * mult, it.intMin, it.intMax);
        *it.intVal = v; if (it.onInt) it.onInt(v);
    } else if (it.kind == ItemKind::FloatSlider && it.floatVal) {
        float v = std::clamp(*it.floatVal - it.floatStep * float(mult), it.floatMin, it.floatMax);
        *it.floatVal = v; if (it.onFloat) it.onFloat(v);
    } else if (it.kind == ItemKind::Choice && !it.choices.empty()) {
        int n = int(it.choices.size());
        int v = ((it.intVal ? *it.intVal : 0) - 1 + n) % n;
        if (it.intVal) *it.intVal = v;
        if (it.onInt) it.onInt(v);
    } else if (it.kind == ItemKind::Toggle && it.boolVal) {
        *it.boolVal = !(*it.boolVal);
        if (it.onToggle) it.onToggle(*it.boolVal);
    }
}

void UiRenderer::handleNavRight(bool fast) {
    MenuPage* p = currentPage();
    if (!p || p->items.empty()) return;
    MenuItem& it = p->items[p->selected];
    int mult = fast ? 5 : 1;
    if (it.kind == ItemKind::IntSlider && it.intVal) {
        int v = std::clamp(*it.intVal + it.intStep * mult, it.intMin, it.intMax);
        *it.intVal = v; if (it.onInt) it.onInt(v);
    } else if (it.kind == ItemKind::FloatSlider && it.floatVal) {
        float v = std::clamp(*it.floatVal + it.floatStep * float(mult), it.floatMin, it.floatMax);
        *it.floatVal = v; if (it.onFloat) it.onFloat(v);
    } else if (it.kind == ItemKind::Choice && !it.choices.empty()) {
        int n = int(it.choices.size());
        int v = ((it.intVal ? *it.intVal : 0) + 1) % n;
        if (it.intVal) *it.intVal = v;
        if (it.onInt) it.onInt(v);
    } else if (it.kind == ItemKind::Toggle && it.boolVal) {
        *it.boolVal = !(*it.boolVal);
        if (it.onToggle) it.onToggle(*it.boolVal);
    }
}

void UiRenderer::handleActivate() {
    MenuPage* p = currentPage();
    if (!p || p->items.empty()) return;
    MenuItem& it = p->items[p->selected];
    switch (it.kind) {
        case ItemKind::Action: if (it.onAction) it.onAction(); break;
        case ItemKind::Toggle:
            if (it.boolVal) { *it.boolVal = !(*it.boolVal); if (it.onToggle) it.onToggle(*it.boolVal); }
            else if (it.onToggle) it.onToggle(true);
            break;
        case ItemKind::Choice:
        case ItemKind::IntSlider:
        case ItemKind::FloatSlider:
            handleNavRight(false);
            break;
        case ItemKind::Submenu: if (!it.targetPageId.empty()) openPage(it.targetPageId); break;
        case ItemKind::Search: typingSearch_ = !typingSearch_; break;
        default: break;
    }
}

void UiRenderer::handleBack() {
    if (typingSearch_) { typingSearch_ = false; return; }
    goBack();
}

void UiRenderer::handleSearchChar(DWORD vk) {
    if (vk == VK_BACK) {
        if (!searchQuery_.empty()) {
            while (!searchQuery_.empty() && (uint8_t(searchQuery_.back()) & 0xC0) == 0x80) searchQuery_.pop_back();
            if (!searchQuery_.empty()) searchQuery_.pop_back();
            if (onSearchChanged_) onSearchChanged_(searchQuery_);
        }
        return;
    }
    if (vk == VK_DELETE) {
        searchQuery_.clear();
        if (onSearchChanged_) onSearchChanged_(searchQuery_);
        return;
    }
    char buf[16] = {};
    int len = keyToText(vk, buf, int(sizeof(buf) - 1));
    if (len > 0 && len < int(sizeof(buf))) {
        buf[len] = '\0';
        if (searchQuery_.size() + size_t(len) <= 48) {
            searchQuery_.append(buf, size_t(len));
            if (onSearchChanged_) onSearchChanged_(searchQuery_);
        }
    }
}

void UiRenderer::onKeyEvent(DWORD key, bool isDown, bool isRepeat) {
    if (!isDown) return;
    if (key >= VK_GAMEPAD_A && key <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT) return;

    if (promptOpen_) { handlePromptKey(key); return; }
    if (welcomeOpen_) { if (!isRepeat) handleWelcomeKey(key); return; }

    if (static_cast<int>(key) == cfg_.cfg().openKey && !isRepeat) {
        lastInputPad_ = false;
        toggleOpen();
        return;
    }
    if (!open_) return;
    lastInputPad_ = false;

    if (key == VK_TAB && !isRepeat) {
        if (currentPage() && currentPage()->id == "search") typingSearch_ = !typingSearch_;
        else openPage("search");
        return;
    }

    if (typingSearch_) {
        if (key == VK_ESCAPE || key == VK_RETURN) { typingSearch_ = false; return; }
        if (key == VK_DOWN) { typingSearch_ = false; handleNavDown(); return; }
        if (key == VK_UP) { typingSearch_ = false; handleNavUp(); return; }
        handleSearchChar(key);
        return;
    }

    if (key == VK_OEM_PLUS && !isRepeat) {
        if (MenuPage* cp = currentPage()) {
            if (!cp->items.empty() && cp->selected >= 0 && cp->selected < int(cp->items.size())) {
                const MenuItem& it = cp->items[cp->selected];
                if (it.kind != ItemKind::Divider && it.kind != ItemKind::Search) toggleFavorite(cp->id, it.label);
            }
        }
        return;
    }

    const auto& c = cfg_.cfg();
    const bool shiftHeld = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;

    // Respect per-group navigation toggles (Arrows, WASD, Numpad, Q/E)!
    if (c.navArrows) {
        if (key == VK_UP)    { handleNavUp(); return; }
        if (key == VK_DOWN)  { handleNavDown(); return; }
        if (key == VK_LEFT)  { handleNavLeft(shiftHeld); return; }
        if (key == VK_RIGHT) { handleNavRight(shiftHeld); return; }
    }
    if (c.navWasd) {
        if (key == 'W') { handleNavUp(); return; }
        if (key == 'S') { handleNavDown(); return; }
        if (key == 'A') { handleNavLeft(shiftHeld); return; }
        if (key == 'D') { handleNavRight(shiftHeld); return; }
    }
    if (c.navNumpad) {
        if (key == VK_NUMPAD8) { handleNavUp(); return; }
        if (key == VK_NUMPAD2) { handleNavDown(); return; }
        if (key == VK_NUMPAD4) { handleNavLeft(shiftHeld); return; }
        if (key == VK_NUMPAD6) { handleNavRight(shiftHeld); return; }
        if (key == VK_NUMPAD5 && !isRepeat) { handleActivate(); return; }
        if (key == VK_NUMPAD0 && !isRepeat) { handleBack(); return; }
    }
    if (c.navQeSections && c.layoutMode == 0 && !isRepeat) {
        if (key == 'Q') { handleCycleSection(-1); return; }
        if (key == 'E') { handleCycleSection(1); return; }
    }
    if (key == VK_RETURN && !isRepeat) { handleActivate(); return; }
    if ((key == VK_BACK || key == VK_ESCAPE) && !isRepeat) { handleBack(); return; }
}

void UiRenderer::handleGamepad(float dt) {
    if (!cfg_.cfg().useGamepad) return;
    VhPad pad{};
    if (!getPadState(&pad)) return;

    const WORD b = pad.buttons;
    const WORD rising = b & ~prevPadButtons_;
    prevPadButtons_ = b;

    const bool combo = (b & 0x0100) && (b & 0x0008);  // LB + D-Pad Right
    if (combo && !padComboLatched_) {
        padComboLatched_ = true;
        lastInputPad_ = true;
        toggleOpen();
        return;
    }
    if (!combo) padComboLatched_ = false;

    if (welcomeOpen_) {
        if (rising & 0x0004) cfg_.cfg().layoutMode = 0;
        if (rising & 0x0008) cfg_.cfg().layoutMode = 1;
        if (rising & 0x1000) handleWelcomeKey(VK_RETURN);
        return;
    }
    if (!open_) return;

    auto fireDir = [&](WORD dir) {
        lastInputPad_ = true;
        if (dir == 0x0001) handleNavUp();
        else if (dir == 0x0002) handleNavDown();
        else if (dir == 0x0004) handleNavLeft(false);
        else if (dir == 0x0008) handleNavRight(false);
    };

    const WORD dirMask = 0x0001 | 0x0002 | 0x0004 | 0x0008;
    const WORD curDir = b & dirMask;
    if (rising & dirMask) {
        padHeldDir_ = rising & dirMask;
        fireDir(padHeldDir_);
        padRepeatTimer_ = 0.34f;
    } else if (curDir && curDir == padHeldDir_) {
        padRepeatTimer_ -= dt;
        if (padRepeatTimer_ <= 0.0f) { fireDir(padHeldDir_); padRepeatTimer_ = 0.085f; }
    } else {
        padHeldDir_ = 0;
    }
    if ((rising & 0x0100) && cfg_.cfg().layoutMode == 0) handleCycleSection(-1);
    if ((rising & 0x0200) && cfg_.cfg().layoutMode == 0) handleCycleSection(1);
    if (rising & 0x1000) { lastInputPad_ = true; handleActivate(); }
    if (rising & 0x2000) { lastInputPad_ = true; handleBack(); }
}

void UiRenderer::handleWelcomeMouse(float mx, float my, bool click) {
    if (!click) return;
    if (inRect(mx, my, welWideBtn_.x, welWideBtn_.y, welWideBtn_.w, welWideBtn_.h)) {
        cfg_.cfg().layoutMode = 0;
    } else if (inRect(mx, my, welCompactBtn_.x, welCompactBtn_.y, welCompactBtn_.w, welCompactBtn_.h)) {
        cfg_.cfg().layoutMode = 1;
    } else if (inRect(mx, my, welPreviewBtn_.x, welPreviewBtn_.y, welPreviewBtn_.w, welPreviewBtn_.h)) {
        cfg_.cfg().showPreviews = !cfg_.cfg().showPreviews;
    } else if (inRect(mx, my, welHudBtn_.x, welHudBtn_.y, welHudBtn_.w, welHudBtn_.h)) {
        cfg_.cfg().showHudPill = !cfg_.cfg().showHudPill;
    } else if (inRect(mx, my, welAnimBtn_.x, welAnimBtn_.y, welAnimBtn_.w, welAnimBtn_.h)) {
        cfg_.cfg().animations = !cfg_.cfg().animations;
    } else if (inRect(mx, my, welStartBtn_.x, welStartBtn_.y, welStartBtn_.w, welStartBtn_.h)) {
        handleWelcomeKey(VK_RETURN);
    }
}

void UiRenderer::handleMouse(float /*dt*/) {
    hoveredSidebarIdx_ = -1;
    hoveredRowIdx_ = -1;
    mouseInside_ = false;
    if ((!open_ && !welcomeOpen_ && !promptOpen_) || !cfg_.cfg().mouseEnabled) {
        mouseRawInit_ = false;
        g_rawDx.store(0, std::memory_order_relaxed);
        g_rawDy.store(0, std::memory_order_relaxed);
        return;
    }

    HWND fg = findForegroundGameWindow();
    if (!fg) {
        prevMouseDown_ = false;
        draggingHeader_ = false;
        draggingResize_ = false;
        draggingSliderIdx_ = -1;
        return;
    }

    float mx = mouseX_, my = mouseY_;
    bool down = false;
    int32_t wheelNow = 0;
    RECT cr{};
    bool haveClient = GetClientRect(fg, &cr) && cr.right > 0 && cr.bottom > 0;
    const bool useRawVirtual = g_riHooked.load(std::memory_order_relaxed) && cfg_.cfg().blockMouseCamera;

    if (useRawVirtual && haveClient) {
        // Drive our overlay cursor from captured raw mouse hardware deltas so even when Vodka pins/hides
        // the OS cursor (e.g. stuck at 1,1197), our menu cursor moves freely 1:1 while camera stays frozen!
        if (!mouseRawInit_) {
            mouseRawInit_ = true;
            g_rawDx.store(0, std::memory_order_relaxed);
            g_rawDy.store(0, std::memory_order_relaxed);
            POINT pt{};
            bool okInit = false;
            if (GetCursorPos(&pt) && ScreenToClient(fg, &pt)) {
                float tx = float(pt.x) / float(cr.right);
                float ty = float(pt.y) / float(cr.bottom);
                if (tx > 0.03f && tx < 0.97f && ty > 0.03f && ty < 0.97f) {
                    mouseX_ = tx;
                    mouseY_ = ty;
                    okInit = true;
                }
            }
            if (!okInit) {
                float mw = (lastW_ > 0.1f) ? lastW_ : 0.44f;
                mouseX_ = std::clamp(cfg_.cfg().posX + mw * 0.45f, 0.08f, 0.92f);
                mouseY_ = std::clamp(cfg_.cfg().posY + 0.16f, 0.08f, 0.92f);
            }
        }
        LONG dx = g_rawDx.exchange(0, std::memory_order_relaxed);
        LONG dy = g_rawDy.exchange(0, std::memory_order_relaxed);
        mx = std::clamp(mouseX_ + float(dx) / float(cr.right), 0.002f, 0.998f);
        my = std::clamp(mouseY_ + float(dy) / float(cr.bottom), 0.002f, 0.998f);
        down = g_mgLDown.load(std::memory_order_relaxed) || ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
        wheelNow = g_mgWheel.load(std::memory_order_relaxed);
    } else {
        RECT clip{};
        bool tightClip = GetClipCursor(&clip) && (clip.right - clip.left <= 6) && (clip.bottom - clip.top <= 6);
        if (tightClip) {
            VhMouse m{};
            m.size = sizeof(m);
            if (!getMouseState(&m) || !m.inside) {
                prevMouseDown_ = false; draggingHeader_ = false; draggingResize_ = false; draggingSliderIdx_ = -1;
                return;
            }
            mx = m.x; my = m.y;
            down = ((m.buttons & 1u) != 0) || g_mgLDown.load(std::memory_order_relaxed);
            wheelNow = m.wheel + g_mgWheel.load(std::memory_order_relaxed);
        } else {
            POINT pt{};
            if (!GetCursorPos(&pt) || !ScreenToClient(fg, &pt) || !haveClient) {
                prevMouseDown_ = false; draggingHeader_ = false; draggingResize_ = false; draggingSliderIdx_ = -1;
                return;
            }
            mx = float(pt.x) / float(cr.right);
            my = float(pt.y) / float(cr.bottom);
            if (mx < -0.02f || mx > 1.02f || my < -0.02f || my > 1.02f) {
                prevMouseDown_ = false; draggingHeader_ = false; draggingResize_ = false; draggingSliderIdx_ = -1;
                return;
            }
            down = g_mgLDown.load(std::memory_order_relaxed) || ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
            wheelNow = g_mgWheel.load(std::memory_order_relaxed);
        }
    }
    mouseInside_ = true;
    mouseX_ = clamp01(mx);
    mouseY_ = clamp01(my);

    struct MouseProxy { float x, y; int32_t wheel; } m{mouseX_, mouseY_, wheelNow};
    const bool click = down && !prevMouseDown_;
    prevMouseDown_ = down;

    if (welcomeOpen_) { handleWelcomeMouse(m.x, m.y, click); return; }
    if (promptOpen_) return;

    // Wheel scrolling
    if (!wheelInit_) { prevWheel_ = m.wheel; wheelInit_ = true; }
    else if (m.wheel != prevWheel_) {
        int notches = (m.wheel - prevWheel_) / 120;
        prevWheel_ = m.wheel;
        if (notches != 0 && inRect(m.x, m.y, lastListX_, lastListY_, lastListW_, lastRowH_ * float(cfg_.cfg().visibleRows + 1))) {
            if (MenuPage* p = currentPage()) {
                int vis = std::max(4, cfg_.cfg().visibleRows);
                int maxS = std::max(0, int(p->items.size()) - vis);
                p->targetScroll = std::clamp(p->targetScroll - float(notches) * 2.0f, 0.0f, float(maxS));
            }
        }
    }

    // Bottom-right corner resize grip drag
    const float grip = 0.018f;
    if (click && inRect(m.x, m.y, lastX_ + lastW_ - grip, lastY_ + lastH_ - grip, grip + 0.005f, grip + 0.005f)) {
        draggingResize_ = true;
        resizeStartX_ = m.x;
        resizeStartW_ = (cfg_.cfg().layoutMode == 0) ? cfg_.cfg().wideWidth : cfg_.cfg().width;
        return;
    }
    if (draggingResize_) {
        if (down) {
            float dw = (m.x - resizeStartX_) / std::max(0.75f, cfg_.cfg().scale);
            if (cfg_.cfg().layoutMode == 0) cfg_.cfg().wideWidth = std::clamp(resizeStartW_ + dw, 0.36f, 0.72f);
            else cfg_.cfg().width = std::clamp(resizeStartW_ + dw, 0.17f, 0.36f);
        } else {
            draggingResize_ = false;
            cfg_.save();
        }
        return;
    }

    // Header buttons & drag
    if (click && inRect(m.x, m.y, lastX_, lastY_, lastW_, lastHeaderH_)) {
        if (inRect(m.x, m.y, lastCloseBtnX_, lastY_, lastCloseBtnW_, lastHeaderH_)) {
            open_ = false;
            return;
        }
        if (inRect(m.x, m.y, lastModeBtnX_, lastY_, lastModeBtnW_, lastHeaderH_)) {
            cfg_.cfg().layoutMode = (cfg_.cfg().layoutMode == 0) ? 1 : 0;
            cfg_.save();
            if (cfg_.cfg().layoutMode == 0 && navStack_.size() == 1 && navStack_[0] == "home") switchSection("self");
            pushToast("Layout Changed", cfg_.cfg().layoutMode == 0 ? "Wide Dashboard" : "Compact List", ToastKind::Info, 1.8f);
            return;
        }
        draggingHeader_ = true;
        dragOffsetX_ = m.x - cfg_.cfg().posX;
        dragOffsetY_ = m.y - cfg_.cfg().posY;
        return;
    }
    if (draggingHeader_) {
        if (down) {
            cfg_.cfg().posX = std::clamp(m.x - dragOffsetX_, 0.0f, std::max(0.0f, 1.0f - lastW_));
            cfg_.cfg().posY = std::clamp(m.y - dragOffsetY_, 0.0f, std::max(0.0f, 0.96f - lastH_));
        } else {
            draggingHeader_ = false;
            cfg_.save();
        }
        return;
    }

    // Wide sidebar hover / click
    if (cfg_.cfg().layoutMode == 0 && inRect(m.x, m.y, lastSidebarX_, lastY_ + lastHeaderH_, lastSidebarW_, lastH_ - lastHeaderH_)) {
        for (int i = 0; i < int(sidebarHits_.size()); ++i) {
            const auto& sh = sidebarHits_[i];
            if (m.y >= sh.y && m.y <= sh.y + sh.h) {
                hoveredSidebarIdx_ = i;
                if (click) { switchSection(sh.pageId); return; }
                break;
            }
        }
    }

    MenuPage* p = currentPage();
    if (!p) return;

    // Slider drag continuation
    if (draggingSliderIdx_ >= 0 && draggingSliderIdx_ < int(p->items.size())) {
        if (down) {
            MenuItem& it = p->items[draggingSliderIdx_];
            float ratio = clamp01((m.x - lastSliderX_) / std::max(0.001f, lastSliderW_));
            if (it.kind == ItemKind::IntSlider && it.intVal) {
                int raw = it.intMin + int(std::round(ratio * float(it.intMax - it.intMin)));
                int snapped = it.intMin + ((raw - it.intMin) / std::max(1, it.intStep)) * it.intStep;
                snapped = std::clamp(snapped, it.intMin, it.intMax);
                if (snapped != *it.intVal) { *it.intVal = snapped; if (it.onInt) it.onInt(snapped); }
            } else if (it.kind == ItemKind::FloatSlider && it.floatVal) {
                float raw = it.floatMin + ratio * (it.floatMax - it.floatMin);
                float snapped = it.floatMin + std::round((raw - it.floatMin) / std::max(0.0001f, it.floatStep)) * it.floatStep;
                snapped = std::clamp(snapped, it.floatMin, it.floatMax);
                if (std::fabs(snapped - *it.floatVal) > 1e-5f) { *it.floatVal = snapped; if (it.onFloat) it.onFloat(snapped); }
            }
            return;
        } else {
            draggingSliderIdx_ = -1;
        }
    }

    // List row hover & click
    if (lastRowH_ > 0.0f && inRect(m.x, m.y, lastListX_, lastListY_, lastListW_, float(lastVisibleCount_) * lastRowH_)) {
        int rel = int((m.y - lastListY_) / lastRowH_);
        int idx = lastFirstIdx_ + rel;
        if (idx >= 0 && idx < int(p->items.size()) && p->items[idx].kind != ItemKind::Divider) {
            hoveredRowIdx_ = idx;
            if (p->selected != idx) p->selected = idx;
            if (click) {
                MenuItem& it = p->items[idx];
                if (it.kind == ItemKind::IntSlider || it.kind == ItemKind::FloatSlider) {
                    if (m.x >= lastSliderX_ - 0.008f) { draggingSliderIdx_ = idx; return; }
                }
                handleActivate();
            }
        }
    }
}

void UiRenderer::update(float dt, const HudSnapshot& /*hud*/) {
    lastDt_ = dt;
    frameMsSmooth_ = frameMsSmooth_ * 0.90f + (dt * 1000.0f) * 0.10f;
    animClock_ += dt;
    nowSec_ += dt;

    std::vector<PendingKey> keys;
    {
        std::lock_guard<std::mutex> lk(keyMtx_);
        if (!pendingKeys_.empty()) keys.swap(pendingKeys_);
    }
    for (const auto& k : keys) onKeyEvent(k.key, k.isDown, k.isRepeat);

    handleGamepad(dt);
    updateMouseGuard();
    handleMouse(dt);
    flushPendingRebuilds();

    if (open_ || welcomeOpen_ || promptOpen_) {
        blockGameInput(currentBlockMask());
    }

    if (nowSec_ >= nextAffinityCheck_) {
        nextAffinityCheck_ = nowSec_ + 2.5;
        applyCaptureAffinity();
    }

    float spd = cfg_.cfg().animations ? 16.0f : 1000.0f;
    if (cfg_.cfg().animations) {
        openAnim_ = expSmooth(openAnim_, open_ ? 1.0f : 0.0f, spd, dt);
        welcomeAnim_ = expSmooth(welcomeAnim_, welcomeOpen_ ? 1.0f : 0.0f, spd, dt);
        pageAnim_ = expSmooth(pageAnim_, 1.0f, 18.0f, dt);
        previewAnim_ = expSmooth(previewAnim_, 1.0f, 16.0f, dt);
    } else {
        openAnim_ = open_ ? 1.0f : 0.0f;
        welcomeAnim_ = welcomeOpen_ ? 1.0f : 0.0f;
        pageAnim_ = 1.0f;
        previewAnim_ = 1.0f;
    }

    if (MenuPage* p = currentPage()) {
        if (cfg_.cfg().animations) p->scrollPos = expSmooth(p->scrollPos, p->targetScroll, 22.0f, dt);
        else p->scrollPos = p->targetScroll;
    }

    std::lock_guard<std::mutex> lk(toastMtx_);
    for (size_t i = 0; i < toasts_.size();) {
        toasts_[i].elapsed += dt;
        if (toasts_[i].elapsed >= toasts_[i].duration) toasts_.erase(toasts_.begin() + ptrdiff_t(i));
        else ++i;
    }
}

void UiRenderer::drawBoxOutline(float x, float y, float w, float h, float th, uint32_t col) {
    draw::strokeRoundRect(x, y, w, h, draw::pxToNormY(6.0f, cfg_.cfg().scale), th, col, 3);
}

void UiRenderer::drawGradientH(float x, float y, float w, float h, uint32_t left, uint32_t right, int steps) {
    if (steps <= 1) { drawRect(x, y, w, h, left); return; }
    float sw = w / float(steps);
    for (int i = 0; i < steps; ++i) {
        float t = float(i) / float(steps - 1);
        drawRect(x + float(i) * sw, y, sw + 0.0005f, h, ColorUtil::lerp(left, right, t));
    }
}

void UiRenderer::drawGradientV(float x, float y, float w, float h, uint32_t top, uint32_t bot, int steps) {
    if (steps <= 1) { drawRect(x, y, w, h, top); return; }
    float sh = h / float(steps);
    for (int i = 0; i < steps; ++i) {
        float t = float(i) / float(steps - 1);
        drawRect(x, y + float(i) * sh, w, sh + 0.0005f, ColorUtil::lerp(top, bot, t));
    }
}

void UiRenderer::drawLogoEmblem(float cx, float cy, float size, float alpha, const Theme& t) {
    float aspect = game::windowAspect();
    float rx = size / aspect, ry = size;
    float hex[12] = {
        cx, cy - ry,
        cx + rx * 0.90f, cy - ry * 0.48f,
        cx + rx * 0.90f, cy + ry * 0.48f,
        cx, cy + ry,
        cx - rx * 0.90f, cy + ry * 0.48f,
        cx - rx * 0.90f, cy - ry * 0.48f
    };
    drawPoly(hex, 6, ColorUtil::withAlpha(t.accent, alpha * 0.24f));
    uint32_t edge = ColorUtil::withAlpha(t.accent2, alpha * 0.96f);
    for (int i = 0; i < 6; ++i) {
        int j = (i + 1) % 6;
        drawLine(hex[i * 2], hex[i * 2 + 1], hex[j * 2], hex[j * 2 + 1], 0.0013f, edge);
    }
    drawLine(cx - rx * 0.90f, cy - ry * 0.48f, cx, cy, 0.0011f, edge);
    drawLine(cx + rx * 0.90f, cy - ry * 0.48f, cx, cy, 0.0011f, edge);
    drawLine(cx, cy, cx, cy + ry, 0.0011f, edge);
}

void UiRenderer::drawHeaderBar(float x, float y, float w, float h, float scale, float alpha, const Theme& t) {
    // Clean header divider (glass backdrop already drawn by rounded outer frame)
    drawRect(x + 0.004f, y + h - 0.0009f, w - 0.008f, 0.0009f, ColorUtil::withAlpha(0xFFFFFF14u, alpha));

    // Rounded logo chip + title
    float aspect = game::windowAspect();
    float chipH = h * 0.62f, chipW = chipH / aspect;
    float chipX = x + 0.010f * scale, chipY = y + (h - chipH) * 0.5f;
    draw::fillRoundRect(chipX, chipY, chipW, chipH, chipH * 0.28f, ColorUtil::withAlpha(t.accent, alpha * 0.16f), 3);
    draw::strokeRoundRect(chipX, chipY, chipW, chipH, chipH * 0.28f, 0.0008f, ColorUtil::withAlpha(t.accent, alpha * 0.42f), 3);
    drawLogoEmblem(chipX + chipW * 0.5f, chipY + chipH * 0.5f, chipH * 0.30f, alpha, t);

    float tx = chipX + chipW + 0.0065f * scale;
    float titleSz = 0.0124f * scale;
    drawTextFont("VICEFART", tx, y + (h - titleSz) * 0.42f, titleSz, ColorUtil::withAlpha(t.textSelected, alpha), 0, 2);
    float w1 = textWidthCached("VICEFART ", titleSz, 2);
    drawTextFont("//", tx + w1, y + (h - titleSz) * 0.42f, titleSz, ColorUtil::withAlpha(t.accent2, alpha), 0, 2);
    float w2 = textWidthCached("// ", titleSz, 2);
    drawTextFont("MOD", tx + w1 + w2, y + (h - titleSz) * 0.42f, titleSz, ColorUtil::withAlpha(t.text, alpha * 0.90f), 0, 2);

    float vSz = 0.0082f * scale;
    float vw = textWidthCached("v0.5", vSz, 2) + 0.008f;
    float vx = tx + w1 + w2 + textWidthCached("MOD", titleSz, 2) + 0.006f;
    if (vx + vw < x + w - 0.125f * scale) {
        draw::fillRoundRect(vx, y + h * 0.29f, vw, h * 0.42f, h * 0.12f, ColorUtil::withAlpha(0xFFFFFF10u, alpha), 3);
        drawTextFont("v0.5", vx + vw * 0.5f, y + h * 0.36f, vSz, ColorUtil::withAlpha(t.textDim, alpha), 1, 2);
    }

    // Close button
    float closeW = 0.022f * scale;
    lastCloseBtnX_ = x + w - closeW - 0.005f;
    lastCloseBtnW_ = closeW;
    drawTextFont("x", lastCloseBtnX_ + closeW * 0.5f, y + (h - 0.0125f * scale) * 0.38f,
                 0.0135f * scale, ColorUtil::withAlpha(t.textDim, alpha), 1, 0);

    // Wide / Compact switcher pill
    const char* modeLbl = (cfg_.cfg().layoutMode == 0) ? "COMPACT" : "WIDE";
    float modeSz = 0.0080f * scale;
    float modeW = textWidthCached(modeLbl, modeSz, 2) + 0.011f;
    float modeH = h * 0.52f;
    float modeX = lastCloseBtnX_ - modeW - 0.004f;
    float modeY = y + (h - modeH) * 0.5f;
    lastModeBtnX_ = modeX;
    lastModeBtnW_ = modeW;
    draw::fillRoundRect(modeX, modeY, modeW, modeH, modeH * 0.38f, ColorUtil::withAlpha(t.accent, alpha * 0.18f), 3);
    draw::strokeRoundRect(modeX, modeY, modeW, modeH, modeH * 0.38f, 0.0008f, ColorUtil::withAlpha(t.accent, alpha * 0.46f), 3);
    drawTextFont(modeLbl, modeX + modeW * 0.5f, modeY + (modeH - modeSz) * 0.42f, modeSz, ColorUtil::withAlpha(t.accent2, alpha), 1, 2);

    // Emerald Connected dot (shown when wide enough)
    if (w >= 0.30f * scale) {
        float labelX = modeX - 0.044f * scale;
        draw::fillCircle(labelX - 0.004f, y + h * 0.50f, 0.0028f * scale, ColorUtil::withAlpha(t.ok, alpha), 12);
        drawTextFont("Connected", labelX + 0.001f, y + (h - 0.0088f * scale) * 0.44f,
                     0.0088f * scale, ColorUtil::withAlpha(t.textDim, alpha), 0, 0);
    }
}

void UiRenderer::drawRow(const MenuItem& item, int idx, float x, float y, float w, float h,
                         float scale, bool selected, float selMix, float alpha, const Theme& t) {
    if (item.kind == ItemKind::Divider) {
        drawTextFont(item.label.c_str(), x + 0.009f * scale, y + h * 0.42f, 0.0080f * scale,
                     ColorUtil::withAlpha(t.accent2, alpha * 0.85f), 0, 2);
        float lw = getTextWidthFont(item.label.c_str(), 0.0080f * scale, 2) + 0.014f * scale;
        if (lw < w - 0.016f) {
            drawRect(x + lw, y + h * 0.58f, w - lw - 0.009f * scale, 0.0008f, ColorUtil::withAlpha(0xFFFFFF16u, alpha));
        }
        return;
    }

    drawRect(x + 0.006f, y + h - 0.0007f, w - 0.012f, 0.0007f, ColorUtil::withAlpha(0xFFFFFF0Cu, alpha));
    if (cfg_.cfg().showStripes && (idx & 1)) {
        drawRect(x + 0.002f, y, w - 0.004f, h, ColorUtil::withAlpha(t.rowAlt, alpha));
    }

    // Smooth hover background if not selected (selection pill itself glides smoothly behind!)
    if (!selected && idx == hoveredRowIdx_) {
        draw::fillRoundRect(x + 0.003f, y + 0.0015f, w - 0.006f, h - 0.003f,
                            draw::pxToNormY(6.0f, scale), ColorUtil::withAlpha(0xFFFFFF0Cu, alpha), 3);
    }

    float padX = 0.010f * scale;
    float fontSz = 0.0110f * scale;
    float ty = y + (h - fontSz) * 0.43f;
    uint32_t textCol = (selected || selMix > 0.4f) ? t.textSelected : t.text;

    std::string label = item.label;
    if (MenuPage* cp = currentPage()) {
        if (isFavorite(cp->id, item.label)) label = "* " + label;
    }

    if (item.kind == ItemKind::Search) {
        std::string shown = searchQuery_.empty() ? "Type to filter all..." : searchQuery_;
        if (typingSearch_ && (int(animClock_ * 2.5f) & 1)) shown += "|";
        draw::fillRoundRect(x + 0.006f, y + 0.0035f, w - 0.012f, h - 0.007f, draw::pxToNormY(6.0f, scale),
                            ColorUtil::withAlpha(0xFFFFFF10u, alpha), 3);
        draw::strokeRoundRect(x + 0.006f, y + 0.0035f, w - 0.012f, h - 0.007f, draw::pxToNormY(6.0f, scale),
                              0.0009f, ColorUtil::withAlpha(typingSearch_ ? t.accent2 : 0xFFFFFF22u, alpha), 3);
        drawTextFont(shown.c_str(), x + 0.013f * scale, ty, fontSz,
                     ColorUtil::withAlpha(searchQuery_.empty() ? t.textMuted : t.textSelected, alpha), 0, 0);
        return;
    }

    float maxLabelW = (item.kind == ItemKind::Action || item.kind == ItemKind::Submenu || item.kind == ItemKind::Info)
        ? w * 0.66f : w * 0.54f;
    std::string trimmed = trimLabel(label, maxLabelW, fontSz, 0);
    drawTextFont(trimmed.c_str(), x + padX, ty, fontSz, ColorUtil::withAlpha(textCol, alpha), 0, 0);

    float rightEdge = x + w - padX;
    if (!item.badge.text.empty() && item.kind != ItemKind::Toggle) {
        float bsz = 0.0072f * scale;
        float bw = textWidthCached(item.badge.text, bsz, 2) + 0.007f;
        float bh = h * 0.42f;
        float bx = x + padX + textWidthCached(trimmed, fontSz, 0) + 0.005f;
        if (bx + bw < x + w * 0.72f) {
            uint32_t bc = item.badge.color ? item.badge.color : t.accent;
            draw::fillRoundRect(bx, y + (h - bh) * 0.5f, bw, bh, bh * 0.35f, ColorUtil::withAlpha(bc, alpha * 0.18f), 3);
            drawTextFont(item.badge.text.c_str(), bx + bw * 0.5f, y + (h - bsz) * 0.43f, bsz, ColorUtil::withAlpha(bc, alpha), 1, 2);
        }
    }

    // Modern pill controls!
    const float aspect = game::windowAspect();
    if (item.kind == ItemKind::Toggle) {
        bool on = item.boolVal && *item.boolVal;
        std::string key = (currentPage() ? currentPage()->id : "") + ":" + std::to_string(idx);
        float& anim = toggleAnims_[key];
        anim = expSmooth(anim, on ? 1.0f : 0.0f, cfg_.cfg().animations ? 20.0f : 100.0f, lastDt_);

        float th = h * 0.49f;
        float tw = th * 1.88f / aspect;
        float tx = rightEdge - tw;
        float ty2 = y + (h - th) * 0.5f;
        uint32_t trackCol = ColorUtil::lerp(t.toggleOff, t.toggleOn, anim);
        draw::fillRoundRect(tx, ty2, tw, th, th * 0.5f, ColorUtil::withAlpha(trackCol, alpha), 4);
        float knobR = th * 0.36f;
        float kpad = th * 0.5f / aspect;
        float kx = tx + kpad + (tw - kpad * 2.0f) * anim;
        draw::fillCircle(kx, ty2 + th * 0.5f, knobR, ColorUtil::withAlpha(t.toggleKnob, alpha), 12);
    } else if (item.kind == ItemKind::IntSlider || item.kind == ItemKind::FloatSlider) {
        float targetRatio = 0.0f;
        char valBuf[32] = {};
        if (item.kind == ItemKind::IntSlider && item.intVal) {
            targetRatio = clamp01(float(*item.intVal - item.intMin) / std::max(1.0f, float(item.intMax - item.intMin)));
            std::snprintf(valBuf, sizeof(valBuf), "%d", *item.intVal);
        } else if (item.kind == ItemKind::FloatSlider && item.floatVal) {
            targetRatio = clamp01((*item.floatVal - item.floatMin) / std::max(1e-5f, item.floatMax - item.floatMin));
            std::snprintf(valBuf, sizeof(valBuf), item.floatFmt.c_str(), *item.floatVal);
        }
        std::string skey = (currentPage() ? currentPage()->id : "") + ":s" + std::to_string(idx);
        float& ratio = sliderAnims_[skey];
        if (cfg_.cfg().animations) ratio = expSmooth(ratio, targetRatio, 24.0f, lastDt_);
        else ratio = targetRatio;
        float valW = 0.032f * scale;
        float trackW = std::min(0.068f * scale, w * 0.27f);
        float trackX = rightEdge - valW - trackW - 0.004f;
        float trackH = 0.0038f * scale;
        float trackY = y + (h - trackH) * 0.5f;
        if (selected) { lastSliderX_ = trackX; lastSliderW_ = trackW; }
        draw::fillRoundRect(trackX, trackY, trackW, trackH, trackH * 0.5f, ColorUtil::withAlpha(t.sliderTrack, alpha), 2);
        if (ratio > 0.01f) {
            draw::fillRoundRect(trackX, trackY, trackW * ratio, trackH, trackH * 0.5f, ColorUtil::withAlpha(t.accent, alpha), 2);
        }
        float kx = trackX + trackW * ratio;
        float ky = y + h * 0.5f;
        draw::fillCircle(kx, ky, 0.0054f * scale, ColorUtil::withAlpha(t.accent, alpha), 12);
        draw::fillCircle(kx, ky, 0.0036f * scale, ColorUtil::withAlpha(t.textSelected, alpha), 12);
        drawTextFont(valBuf, rightEdge, ty + 0.0005f, 0.0094f * scale, ColorUtil::withAlpha(t.accent2, alpha), 2, 2);
    } else if (item.kind == ItemKind::Choice && !item.choices.empty()) {
        int ci = std::clamp(item.intVal ? *item.intVal : 0, 0, int(item.choices.size()) - 1);
        std::string shown = "< " + item.choices[ci] + " >";
        float csz = 0.0088f * scale;
        float cw = textWidthCached(shown, csz, 2) + 0.011f;
        float ch = h * 0.56f;
        float cx = rightEdge - cw;
        draw::fillRoundRect(cx, y + (h - ch) * 0.5f, cw, ch, ch * 0.36f,
                            ColorUtil::withAlpha(selected ? t.accent : 0xFFFFFF10u, alpha * (selected ? 0.30f : 0.72f)), 3);
        draw::strokeRoundRect(cx, y + (h - ch) * 0.5f, cw, ch, ch * 0.36f, 0.0007f,
                              ColorUtil::withAlpha(selected ? t.accent2 : 0xFFFFFF1Eu, alpha), 3);
        drawTextFont(shown.c_str(), cx + cw * 0.5f, y + (h - csz) * 0.43f, csz,
                     ColorUtil::withAlpha(selected ? t.textSelected : t.text, alpha), 1, 2);
    } else if (item.kind == ItemKind::Submenu) {
        if (!item.rightText.empty()) {
            drawTextFont(item.rightText.c_str(), rightEdge - 0.010f * scale, ty, 0.0090f * scale,
                         ColorUtil::withAlpha(t.textMuted, alpha), 2, 2);
        }
        drawTextFont(">", rightEdge, ty - 0.0005f, 0.0112f * scale, ColorUtil::withAlpha(selected ? t.accent2 : t.textDim, alpha), 2, 2);
    } else if (item.kind == ItemKind::Info) {
        std::string val = item.dynamicRight ? item.dynamicRight() : item.rightText;
        drawTextFont(val.c_str(), rightEdge, ty, 0.0095f * scale, ColorUtil::withAlpha(t.accent2, alpha), 2, 2);
    } else if (item.kind == ItemKind::Action && !item.rightText.empty()) {
        std::string rt = trimLabel(item.rightText, w * 0.24f, 0.0085f * scale, 2);
        drawTextFont(rt.c_str(), rightEdge, ty + 0.0008f, 0.0085f * scale,
                     ColorUtil::withAlpha(selected ? t.accent2 : t.textMuted, alpha), 2, 2);
    }
}

void UiRenderer::drawFooter(float x, float y, float w, float h, float scale, float alpha, bool wide, const Theme& t) {
    drawRect(x + 0.004f, y, w - 0.008f, 0.0008f, ColorUtil::withAlpha(0xFFFFFF12u, alpha));
    const char* txt = wide
        ? "Enter Select  |  Q/E Section  |  Tab Search  |  = Pin  |  Drag Header / Corner"
        : "Enter  |  Tab Search  |  = Pin  |  Drag Corner";
    drawTextFont(txt, x + 0.010f * scale, y + (h - 0.0080f * scale) * 0.42f,
                 0.0080f * scale, ColorUtil::withAlpha(t.textMuted, alpha), 0, 2);
    drawLine(x + w - 0.010f, y + h - 0.003f, x + w - 0.003f, y + h - 0.010f, 0.0010f, ColorUtil::withAlpha(t.accent2, alpha * 0.65f));
    drawLine(x + w - 0.006f, y + h - 0.003f, x + w - 0.003f, y + h - 0.006f, 0.0010f, ColorUtil::withAlpha(t.accent2, alpha * 0.65f));
}

void UiRenderer::drawWideFrame(float alpha, const Theme& t) {
    const auto& c = cfg_.cfg();
    const float sc = c.scale;
    const float glass = c.glassOpacity;
    const float rOuter = draw::pxToNormY(c.cornerRadius, sc);
    const float rCard = draw::pxToNormY(std::max(4.0f, c.cornerRadius * 0.62f), sc);

    const float w = std::clamp(c.wideWidth * sc, 0.36f, 0.72f);
    const float headerH = 0.039f * sc;
    const float topBarH = 0.041f * sc;
    const float rowH = 0.0295f * sc;
    const int vis = std::max(6, c.visibleRows);
    const float listH = float(vis) * rowH;
    const float descH = c.showDescription ? (0.032f * sc) : 0.0f;
    const float footerH = c.showFooter ? (0.022f * sc) : 0.0f;
    const float totalH = headerH + topBarH + listH + descH + footerH + 0.012f * sc;

    float x = std::clamp(c.posX, 0.0f, std::max(0.0f, 1.0f - w));
    float y = std::clamp(c.posY, 0.0f, std::max(0.0f, 1.0f - totalH));
    y += (1.0f - easeOutCubic(openAnim_)) * 0.010f;

    lastX_ = x; lastY_ = y; lastW_ = w; lastH_ = totalH; lastHeaderH_ = headerH;

    // Soft floating drop shadow + rounded glass window
    draw::fillRoundRect(x - 0.002f, y + 0.004f, w + 0.004f, totalH + 0.003f, rOuter, ColorUtil::withAlpha(0x00000072u, alpha), 5);
    draw::fillRoundRect(x, y, w, totalH, rOuter, glassCol(t.panelBg, glass, alpha), 5);
    if (c.showBorder) {
        draw::strokeRoundRect(x, y, w, totalH, rOuter, 0.0010f, ColorUtil::withAlpha(0xFFFFFF1Eu, alpha), 5);
    }

    drawHeaderBar(x, y, w, headerH, sc, alpha, t);

    // Sidebar (23% of width)
    const float sideW = w * 0.23f;
    const float bodyY = y + headerH;
    const float bodyH = totalH - headerH - footerH;
    lastSidebarX_ = x; lastSidebarW_ = sideW; lastSidebarY0_ = bodyY;
    sidebarHits_.clear();

    draw::fillRoundRect(x + 0.003f, bodyY + 0.003f, sideW - 0.006f, bodyH - 0.006f, rCard,
                        ColorUtil::withAlpha(0x03071266u, alpha * (glass / 0.80f)), 4);
    drawRect(x + sideW - 0.0008f, bodyY, 0.0008f, bodyH, ColorUtil::withAlpha(0xFFFFFF12u, alpha));

    std::string activePid = activeSidebarPageId();
    std::string prevGrp;
    float sy = bodyY + 0.007f * sc;
    float navH = std::min(0.0205f * sc, (bodyH - 0.048f * sc) / float(std::max(1, int(sidebar_.size()) + 3)));
    // First pass: locate active pill Y so it can glide smoothly between sections!
    float actTargetY = sy;
    bool foundAct = false;
    {
        float ty = sy; std::string pg;
        for (size_t i = 0; i < sidebar_.size(); ++i) {
            if (sidebar_[i].group != pg) { if (!pg.empty()) ty += 0.0035f * sc; ty += 0.0115f * sc; pg = sidebar_[i].group; }
            if (sidebar_[i].pageId == activePid) { actTargetY = ty; foundAct = true; break; }
            ty += navH + 0.0015f * sc;
        }
    }
    if (foundAct) {
        if (!sidebarSelInit_ || !c.animations) { sidebarSelY_ = actTargetY; sidebarSelInit_ = true; }
        else sidebarSelY_ = expSmooth(sidebarSelY_, actTargetY, 22.0f, lastDt_);
        float nx = x + 0.006f * sc, nw = sideW - 0.012f * sc;
        draw::fillRoundRect(nx, sidebarSelY_, nw, navH, navH * 0.34f, ColorUtil::withAlpha(t.accent, alpha * 0.22f), 3);
        draw::strokeRoundRect(nx, sidebarSelY_, nw, navH, navH * 0.34f, 0.0008f, ColorUtil::withAlpha(t.accent, alpha * 0.52f), 3);
    }
    for (size_t i = 0; i < sidebar_.size(); ++i) {
        const auto& s = sidebar_[i];
        if (s.group != prevGrp) {
            if (!prevGrp.empty()) sy += 0.0035f * sc;
            drawTextFont(s.group.c_str(), x + 0.011f * sc, sy + 0.001f, 0.0070f * sc,
                         ColorUtil::withAlpha(t.textMuted, alpha * 0.88f), 0, 2);
            sy += 0.0115f * sc;
            prevGrp = s.group;
        }
        bool act = (s.pageId == activePid);
        bool hov = (int(i) == hoveredSidebarIdx_);
        float nx = x + 0.006f * sc, nw = sideW - 0.012f * sc;
        if (!act && hov) {
            draw::fillRoundRect(nx, sy, nw, navH, navH * 0.34f, ColorUtil::withAlpha(0xFFFFFF0Eu, alpha), 3);
        }
        drawTextFont(s.label.c_str(), nx + 0.009f * sc, sy + (navH - 0.0096f * sc) * 0.42f,
                     0.0096f * sc, ColorUtil::withAlpha(act ? t.textSelected : (hov ? t.text : t.textDim), alpha), 0, 0);
        sidebarHits_.push_back({sy, navH, s.pageId});
        sy += navH + 0.0015f * sc;
    }

    // Right main pane (smooth page fade + subtle slide)
    const float pgFade = c.animations ? (0.35f + 0.65f * easeOutCubic(pageAnim_)) : 1.0f;
    const float pgSlideX = c.animations ? ((1.0f - easeOutCubic(pageAnim_)) * 0.006f) : 0.0f;
    const float mainAlpha = alpha * pgFade;
    const float mainX = x + sideW + 0.009f * sc + pgSlideX;
    const float mainW = w - sideW - 0.018f * sc;
    MenuPage* p = currentPage();

    std::string grp = activeSidebarGroup();
    drawTextFont(grp.c_str(), mainX, bodyY + 0.006f * sc, 0.0076f * sc, ColorUtil::withAlpha(t.accent2, alpha * 0.90f), 0, 2);
    drawTextFont(breadcrumbText().c_str(), mainX, bodyY + 0.017f * sc, 0.0128f * sc, ColorUtil::withAlpha(t.textSelected, alpha), 0, 2);

    int activeCnt = activeToggleCount();
    char abuf[32];
    std::snprintf(abuf, sizeof(abuf), "%d ACTIVE", activeCnt);
    float asz = 0.0078f * sc;
    float aw = textWidthCached(abuf, asz, 2) + 0.011f;
    float ah = 0.018f * sc;
    float ax = mainX + mainW - aw;
    float ay = bodyY + 0.012f * sc;
    draw::fillRoundRect(ax, ay, aw, ah, ah * 0.5f,
                        ColorUtil::withAlpha(activeCnt > 0 ? t.ok : 0xFFFFFF10u, alpha * (activeCnt > 0 ? 0.16f : 1.0f)), 3);
    draw::strokeRoundRect(ax, ay, aw, ah, ah * 0.5f, 0.0008f,
                          ColorUtil::withAlpha(activeCnt > 0 ? t.ok : 0xFFFFFF20u, alpha * 0.65f), 3);
    drawTextFont(abuf, ax + aw * 0.5f, ay + (ah - asz) * 0.42f, asz,
                 ColorUtil::withAlpha(activeCnt > 0 ? t.ok : t.textDim, alpha), 1, 2);

    drawRect(x + sideW, bodyY + topBarH - 0.0008f, w - sideW, 0.0008f, ColorUtil::withAlpha(0xFFFFFF12u, alpha));

    bool hasPreview = false;
    PreviewInfo prevInfo{};
    if (c.showPreviews && p && !p->items.empty() && p->selected >= 0 && p->selected < int(p->items.size())) {
        if (p->items[p->selected].preview.kind != PreviewKind::None) {
            hasPreview = true;
            prevInfo = p->items[p->selected].preview;
        }
    }

    const float contentY = bodyY + topBarH + 0.006f * sc;
    const float listW = hasPreview ? (mainW * 0.575f) : mainW;

    // Rounded sub-section card around rows
    draw::fillRoundRect(mainX, contentY, listW, listH, rCard, ColorUtil::withAlpha(0xFFFFFF08u, alpha), 4);
    draw::strokeRoundRect(mainX, contentY, listW, listH, rCard, 0.0008f, ColorUtil::withAlpha(0xFFFFFF14u, alpha), 4);

    lastListX_ = mainX; lastListY_ = contentY; lastListW_ = listW; lastRowH_ = rowH;
    lastVisibleCount_ = 0; lastFirstIdx_ = 0;

    if (p && !p->items.empty()) {
        int total = int(p->items.size());
        int first = std::clamp(int(std::round(p->scrollPos)), 0, std::max(0, total - vis));
        int count = std::min(vis, total - first);
        lastFirstIdx_ = first; lastVisibleCount_ = count;

        // Smoothly gliding selection pill!
        if (p->selected >= first && p->selected < first + count) {
            float targetY = contentY + float(p->selected - first) * rowH;
            if (!selVisualInit_ || !c.animations) { selVisualY_ = targetY; selVisualInit_ = true; }
            else selVisualY_ = expSmooth(selVisualY_, targetY, 24.0f, lastDt_);
            float rowInnerW = listW - (total > vis ? 0.006f : 0.0f) - 0.006f;
            draw::fillRoundRect(mainX + 0.003f, selVisualY_ + 0.0015f, rowInnerW, rowH - 0.003f,
                                draw::pxToNormY(6.0f, sc), ColorUtil::withAlpha(t.selBg, mainAlpha), 3);
            draw::fillRoundRect(mainX + 0.003f, selVisualY_ + 0.004f, 0.0022f * sc, rowH - 0.008f,
                                0.0011f, ColorUtil::withAlpha(t.selBar, mainAlpha), 2);
        }

        for (int i = 0; i < count; ++i) {
            int idx = first + i;
            bool sel = (idx == p->selected);
            drawRow(p->items[idx], idx, mainX, contentY + float(i) * rowH,
                    listW - (total > vis ? 0.005f : 0.0f), rowH, sc, sel, sel ? 1.0f : 0.0f, mainAlpha, t);
        }

        if (total > vis) {
            float barX = mainX + listW - 0.0040f, barW = 0.0028f;
            float frac = float(vis) / float(total);
            float pos = float(first) / float(std::max(1, total - vis));
            float th = std::max(0.020f, listH * frac);
            draw::fillRoundRect(barX, contentY + 0.003f, barW, listH - 0.006f, barW * 0.5f, ColorUtil::withAlpha(t.scrollTrack, mainAlpha), 2);
            draw::fillRoundRect(barX, contentY + 0.003f + (listH - 0.006f - th) * pos, barW, th, barW * 0.5f, ColorUtil::withAlpha(t.scrollThumb, mainAlpha), 2);
        }

        // Embedded rounded preview card INSIDE the Wide frame with smooth fade on item switch!
        if (hasPreview) {
            std::string pkey = prevInfo.title + "|" + prevInfo.modelName;
            if (pkey != lastPreviewKey_) {
                lastPreviewKey_ = pkey;
                previewAnim_ = c.animations ? 0.25f : 1.0f;
            }
            float pvAlpha = mainAlpha * (c.animations ? easeOutCubic(previewAnim_) : 1.0f);
            float px = mainX + listW + 0.008f * sc;
            float pw = mainW - listW - 0.008f * sc;
            float ph = listH + descH;
            previews_.drawCard(prevInfo, px, contentY, pw, ph, pvAlpha, sc, nowSec_, t);
        }
    } else {
        drawTextFont("No options in this section.", mainX + listW * 0.5f, contentY + listH * 0.45f,
                     0.0105f * sc, ColorUtil::withAlpha(t.textMuted, alpha), 1, 0);
    }

    if (c.showDescription && p && !p->items.empty() && p->selected >= 0 && p->selected < int(p->items.size())) {
        float dy = contentY + listH + 0.005f * sc;
        float dh = descH - 0.005f * sc;
        draw::fillRoundRect(mainX, dy, listW, dh, rCard * 0.8f, ColorUtil::withAlpha(0xFFFFFF06u, alpha), 3);
        drawWrappedText(p->items[p->selected].description.empty() ? "Select an option to apply or browse." : p->items[p->selected].description,
                        mainX + 0.008f * sc, dy + 0.0045f * sc, listW - 0.016f * sc,
                        0.0088f * sc, 0.0115f * sc, ColorUtil::withAlpha(t.textDim, alpha), 2);
    }

    if (c.showFooter) drawFooter(x, y + totalH - footerH, w, footerH, sc, alpha, true, t);
}

void UiRenderer::drawCompactFrame(float alpha, const Theme& t) {
    const auto& c = cfg_.cfg();
    const float sc = c.scale;
    const float glass = c.glassOpacity;
    const float rOuter = draw::pxToNormY(c.cornerRadius, sc);
    const float w = std::clamp(c.width * sc, 0.17f, 0.36f);
    const float headerH = 0.039f * sc;
    const float crumbH = c.showBreadcrumb ? (0.023f * sc) : 0.0f;
    const float rowH = 0.0285f * sc;
    const int vis = std::max(6, c.visibleRows);
    const float listH = float(vis) * rowH;
    const float descH = c.showDescription ? (0.033f * sc) : 0.0f;
    const float footerH = c.showFooter ? (0.021f * sc) : 0.0f;
    const float totalH = headerH + crumbH + listH + descH + footerH;

    float x = std::clamp(c.posX, 0.0f, std::max(0.0f, 1.0f - w));
    float y = std::clamp(c.posY, 0.0f, std::max(0.0f, 1.0f - totalH));
    y += (1.0f - easeOutCubic(openAnim_)) * 0.010f;

    lastX_ = x; lastY_ = y; lastW_ = w; lastH_ = totalH; lastHeaderH_ = headerH;
    sidebarHits_.clear();

    draw::fillRoundRect(x - 0.002f, y + 0.004f, w + 0.004f, totalH + 0.003f, rOuter, ColorUtil::withAlpha(0x00000072u, alpha), 5);
    draw::fillRoundRect(x, y, w, totalH, rOuter, glassCol(t.panelBg, glass, alpha), 5);
    if (c.showBorder) {
        draw::strokeRoundRect(x, y, w, totalH, rOuter, 0.0010f, ColorUtil::withAlpha(0xFFFFFF1Eu, alpha), 5);
    }

    drawHeaderBar(x, y, w, headerH, sc, alpha, t);

    float cy = y + headerH;
    if (c.showBreadcrumb) {
        drawRect(x + 0.004f, cy + crumbH - 0.0007f, w - 0.008f, 0.0007f, ColorUtil::withAlpha(0xFFFFFF12u, alpha));
        drawTextFont(breadcrumbText().c_str(), x + 0.009f * sc, cy + 0.0055f * sc, 0.0090f * sc, ColorUtil::withAlpha(t.accent2, alpha), 0, 2);
        char cntBuf[24];
        std::snprintf(cntBuf, sizeof(cntBuf), "%d ON", activeToggleCount());
        drawTextFont(cntBuf, x + w - 0.009f * sc, cy + 0.006f * sc, 0.0082f * sc, ColorUtil::withAlpha(t.ok, alpha), 2, 2);
        cy += crumbH;
    }

    MenuPage* p = currentPage();
    lastListX_ = x; lastListY_ = cy; lastListW_ = w; lastRowH_ = rowH;
    lastVisibleCount_ = 0; lastFirstIdx_ = 0;

    if (p && !p->items.empty()) {
        int total = int(p->items.size());
        int first = std::clamp(int(std::round(p->scrollPos)), 0, std::max(0, total - vis));
        int count = std::min(vis, total - first);
        lastFirstIdx_ = first; lastVisibleCount_ = count;

        if (p->selected >= first && p->selected < first + count) {
            float targetY = cy + float(p->selected - first) * rowH;
            if (!selVisualInit_) { selVisualY_ = targetY; selVisualInit_ = true; }
            else selVisualY_ = expSmooth(selVisualY_, targetY, cfg_.cfg().animations ? 24.0f : 100.0f, lastDt_);
            float rowInnerW = w - (total > vis ? 0.006f : 0.0f) - 0.006f;
            draw::fillRoundRect(x + 0.003f, selVisualY_ + 0.0015f, rowInnerW, rowH - 0.003f,
                                draw::pxToNormY(6.0f, sc), ColorUtil::withAlpha(t.selBg, alpha), 3);
            draw::fillRoundRect(x + 0.003f, selVisualY_ + 0.004f, 0.0022f * sc, rowH - 0.008f,
                                0.0011f, ColorUtil::withAlpha(t.selBar, alpha), 2);
        }

        for (int i = 0; i < count; ++i) {
            int idx = first + i;
            bool sel = (idx == p->selected);
            drawRow(p->items[idx], idx, x, cy + float(i) * rowH,
                    w - (total > vis ? 0.0045f : 0.0f), rowH, sc, sel, sel ? 1.0f : 0.0f, alpha, t);
        }
        if (total > vis) {
            float barX = x + w - 0.0040f, barW = 0.0028f;
            float frac = float(vis) / float(total);
            float pos = float(first) / float(std::max(1, total - vis));
            float th = std::max(0.020f, listH * frac);
            draw::fillRoundRect(barX, cy + 0.003f, barW, listH - 0.006f, barW * 0.5f, ColorUtil::withAlpha(t.scrollTrack, alpha), 2);
            draw::fillRoundRect(barX, cy + 0.003f + (listH - 0.006f - th) * pos, barW, th, barW * 0.5f, ColorUtil::withAlpha(t.scrollThumb, alpha), 2);
        }
        cy += listH;

        if (c.showPreviews && p->selected >= 0 && p->selected < int(p->items.size())) {
            const auto& sel = p->items[p->selected];
            if (sel.preview.kind != PreviewKind::None) {
                std::string pkey = sel.preview.title + "|" + sel.preview.modelName;
                if (pkey != lastPreviewKey_) {
                    lastPreviewKey_ = pkey;
                    previewAnim_ = c.animations ? 0.25f : 1.0f;
                }
                float pvAlpha = alpha * (c.animations ? easeOutCubic(previewAnim_) : 1.0f);
                float pw = 0.185f * sc;
                float ph = std::min(totalH, 0.285f * sc);
                float px = x + w + 0.008f;
                if (px + pw > 0.992f) px = std::max(0.008f, x - pw - 0.008f);
                previews_.drawCard(sel.preview, px, y, pw, ph, pvAlpha, sc, nowSec_, t);
            }
        }
    } else {
        cy += listH;
    }

    if (c.showDescription && p && !p->items.empty() && p->selected >= 0 && p->selected < int(p->items.size())) {
        drawRect(x + 0.004f, cy, w - 0.008f, 0.0007f, ColorUtil::withAlpha(0xFFFFFF12u, alpha));
        drawWrappedText(p->items[p->selected].description, x + 0.009f * sc, cy + 0.005f * sc,
                        w - 0.018f * sc, 0.0088f * sc, 0.0115f * sc, ColorUtil::withAlpha(t.textDim, alpha), 2);
        cy += descH;
    }
    if (c.showFooter) drawFooter(x, cy, w, footerH, sc, alpha, false, t);
}

void UiRenderer::drawWelcomeOverlay(float alpha, const Theme& t) {
    if (alpha <= 0.02f) return;
    // Floating compact top-left card (NO full-screen blackout overlay!)
    const auto& c = cfg_.cfg();
    const float sc = std::clamp(c.scale, 0.85f, 1.20f);
    const float rOuter = draw::pxToNormY(c.cornerRadius, sc);
    const float mw = 0.285f * sc, mh = 0.415f * sc;
    const float mx = std::clamp(c.posX, 0.012f, 1.0f - mw - 0.012f);
    const float my = std::clamp(c.posY, 0.018f, 1.0f - mh - 0.018f) + (c.animations ? (1.0f - easeOutCubic(alpha)) * 0.012f : 0.0f);

    draw::fillRoundRect(mx - 0.002f, my + 0.004f, mw + 0.004f, mh + 0.003f, rOuter, ColorUtil::withAlpha(0x0000007Au, alpha), 5);
    draw::fillRoundRect(mx, my, mw, mh, rOuter, glassCol(t.panelBg, c.glassOpacity, alpha), 5);
    draw::strokeRoundRect(mx, my, mw, mh, rOuter, 0.0010f, ColorUtil::withAlpha(0xFFFFFF22u, alpha), 5);

    drawLogoEmblem(mx + mw * 0.5f, my + 0.036f * sc, 0.016f * sc, alpha, t);
    drawTextFont("WELCOME TO VICEFART", mx + mw * 0.5f, my + 0.062f * sc, 0.0155f * sc,
                 ColorUtil::withAlpha(t.textSelected, alpha), 1, 2);
    drawTextFont("V0.5  |  FLOATING STORY-MODE MENU", mx + mw * 0.5f, my + 0.084f * sc, 0.0080f * sc,
                 ColorUtil::withAlpha(t.accent2, alpha * 0.90f), 1, 2);

    float gap = 0.010f * sc;
    float cw = (mw - 0.032f * sc - gap) * 0.5f;
    float ch = 0.064f * sc;
    float cy = my + 0.112f * sc;
    float lx = mx + 0.016f * sc;
    float rx = lx + cw + gap;
    welWideBtn_ = {lx, cy, cw, ch};
    welCompactBtn_ = {rx, cy, cw, ch};
    bool isWide = (c.layoutMode == 0);

    auto drawModeCard = [&](const RectF& r, bool active, const char* title, const char* sub) {
        draw::fillRoundRect(r.x, r.y, r.w, r.h, draw::pxToNormY(9.0f, sc),
                            ColorUtil::withAlpha(active ? t.accent : 0xFFFFFF0Cu, alpha * (active ? 0.24f : 0.72f)), 4);
        draw::strokeRoundRect(r.x, r.y, r.w, r.h, draw::pxToNormY(9.0f, sc), active ? 0.0013f : 0.0008f,
                              ColorUtil::withAlpha(active ? t.accent2 : 0xFFFFFF1Cu, alpha), 4);
        drawTextFont(title, r.x + r.w * 0.5f, r.y + 0.013f * sc, 0.0105f * sc,
                     ColorUtil::withAlpha(active ? t.textSelected : t.text, alpha), 1, 2);
        drawTextFont(sub, r.x + r.w * 0.5f, r.y + 0.033f * sc, 0.0082f * sc,
                     ColorUtil::withAlpha(active ? t.accent2 : t.textDim, alpha), 1, 0);
        if (active) {
            drawTextFont("SELECTED", r.x + r.w * 0.5f, r.y + 0.049f * sc, 0.0070f * sc,
                         ColorUtil::withAlpha(t.ok, alpha), 1, 2);
        }
    };
    drawModeCard(welWideBtn_, isWide, "WIDE", "2-col + embedded preview");
    drawModeCard(welCompactBtn_, !isWide, "COMPACT", "Slim list + side preview");

    float py = cy + ch + 0.011f * sc;
    float pw = mw - 0.032f * sc;
    float ph = 0.028f * sc;
    auto drawWelToggle = [&](RectF& r, float yPos, const char* lbl, bool on) {
        r = {lx, yPos, pw, ph};
        draw::fillRoundRect(lx, yPos, pw, ph, draw::pxToNormY(7.0f, sc), ColorUtil::withAlpha(0xFFFFFF0Au, alpha), 3);
        draw::strokeRoundRect(lx, yPos, pw, ph, draw::pxToNormY(7.0f, sc), 0.0008f,
                              ColorUtil::withAlpha(on ? t.accent : 0xFFFFFF1Au, alpha), 3);
        drawTextFont(lbl, lx + 0.010f * sc, yPos + 0.007f * sc, 0.0092f * sc, ColorUtil::withAlpha(t.text, alpha), 0, 0);
        drawTextFont(on ? "ON" : "OFF", lx + pw - 0.012f * sc, yPos + 0.007f * sc, 0.0092f * sc,
                     ColorUtil::withAlpha(on ? t.ok : t.textMuted, alpha), 2, 2);
    };
    drawWelToggle(welPreviewBtn_, py, "Live Previews  [P]", c.showPreviews);
    drawWelToggle(welHudBtn_, py + ph + 0.007f * sc, "Top-Right FPS Watermark  [H]", c.showHudPill);
    drawWelToggle(welAnimBtn_, py + (ph + 0.007f * sc) * 2.0f, "Smooth Animations  [M]", c.animations);

    float by = py + (ph + 0.007f * sc) * 3.0f + 0.005f * sc;
    float bh = 0.056f * sc;
    draw::fillRoundRect(lx, by, pw, bh, draw::pxToNormY(7.0f, sc), ColorUtil::withAlpha(0x04081299u, alpha), 3);
    std::string kStr = "Keybind: " + ConfigManager::keyName(c.openKey) + "  (Vicefart.ini)";
    drawTextFont(kStr.c_str(), lx + 0.010f * sc, by + 0.008f * sc, 0.0084f * sc, ColorUtil::withAlpha(t.text, alpha), 0, 0);
    drawTextFont("Arrows / WASD / Numpad toggles in Settings", lx + 0.010f * sc, by + 0.023f * sc, 0.0080f * sc, ColorUtil::withAlpha(t.textDim, alpha), 0, 0);
    drawTextFont("Drag header to move  |  Drag corner to resize", lx + 0.010f * sc, by + 0.038f * sc, 0.0080f * sc, ColorUtil::withAlpha(t.textDim, alpha), 0, 0);

    float sw = 0.140f * sc, sh = 0.031f * sc;
    float sx = mx + (mw - sw) * 0.5f;
    float sy = my + mh - sh - 0.015f * sc;
    welStartBtn_ = {sx, sy, sw, sh};
    draw::fillRoundRect(sx, sy, sw, sh, sh * 0.45f, ColorUtil::withAlpha(t.accent, alpha), 4);
    drawTextFont("GET STARTED  [ENTER]", sx + sw * 0.5f, sy + (sh - 0.0096f * sc) * 0.42f, 0.0096f * sc,
                 ColorUtil::withAlpha(0xFFFFFFFFu, alpha), 1, 2);
}

void UiRenderer::drawWrappedText(const std::string& text, float x, float y, float maxW,
                                 float size, float lineStep, uint32_t color, int maxLines) {
    if (text.empty() || maxLines <= 0) return;
    std::string cur;
    int line = 0;
    size_t i = 0;
    while (i < text.size() && line < maxLines) {
        size_t sp = text.find(' ', i);
        if (sp == std::string::npos) sp = text.size();
        std::string word = text.substr(i, sp - i);
        std::string cand = cur.empty() ? word : (cur + " " + word);
        if (!cur.empty() && getTextWidthFont(cand.c_str(), size, 0) > maxW) {
            drawTextFont(cur.c_str(), x, y + float(line) * lineStep, size, color, 0, 0);
            cur = word; ++line;
        } else cur = cand;
        i = (sp < text.size()) ? sp + 1 : sp;
    }
    if (!cur.empty() && line < maxLines) drawTextFont(cur.c_str(), x, y + float(line) * lineStep, size, color, 0, 0);
}

void UiRenderer::drawTextPrompt(const Theme& t) {
    if (!promptOpen_) return;
    float w = 0.28f, h = 0.116f;
    float x = std::clamp(cfg_.cfg().posX + 0.02f, 0.02f, 0.70f);
    float y = std::clamp(cfg_.cfg().posY + 0.04f, 0.04f, 0.80f);
    float r = draw::pxToNormY(12.0f, 1.0f);
    draw::fillRoundRect(x - 0.002f, y + 0.004f, w + 0.004f, h + 0.002f, r, 0x00000080u, 4);
    draw::fillRoundRect(x, y, w, h, r, t.panelBg, 4);
    draw::strokeRoundRect(x, y, w, h, r, 0.0010f, t.border, 4);
    drawTextFont(promptTitle_.c_str(), x + 0.012f, y + 0.012f, 0.0110f, t.textSelected, 0, 2);
    float bx = x + 0.012f, by = y + 0.040f, bw = w - 0.024f, bh = 0.032f;
    draw::fillRoundRect(bx, by, bw, bh, bh * 0.25f, 0x060A14EEu, 3);
    draw::strokeRoundRect(bx, by, bw, bh, bh * 0.25f, 0.0010f, t.accent2, 3);
    std::string shown = promptText_;
    if (int(animClock_ * 2.5f) & 1) shown += "|";
    drawTextFont(shown.c_str(), bx + 0.008f, by + 0.008f, 0.0115f, t.textSelected, 0, 0);
    drawTextFont("Enter Confirm  |  Ctrl+V Paste  |  Esc Cancel", x + 0.012f, y + h - 0.022f, 0.0086f, t.textMuted, 0, 2);
}

void UiRenderer::drawToasts(float /*dt*/, const Theme& t) {
    std::lock_guard<std::mutex> lk(toastMtx_);
    if (toasts_.empty()) return;
    float curY = 0.950f;
    float tw = 0.205f, th = 0.040f, gap = 0.007f;
    float x = 0.018f;
    float r = draw::pxToNormY(9.0f, 1.0f);
    for (int i = int(toasts_.size()) - 1; i >= 0; --i) {
        const Toast& ts = toasts_[i];
        float a = 1.0f;
        if (ts.elapsed < 0.20f) a = ts.elapsed / 0.20f;
        else if (ts.duration - ts.elapsed < 0.35f) a = std::max(0.0f, (ts.duration - ts.elapsed) / 0.35f);
        uint32_t bar = t.accent2;
        if (ts.kind == ToastKind::Success) bar = t.ok;
        else if (ts.kind == ToastKind::Warning) bar = t.warn;
        else if (ts.kind == ToastKind::Error) bar = t.danger;
        float ty = curY - th;
        float ox = x - (1.0f - easeOutCubic(a)) * 0.015f;
        draw::fillRoundRect(ox, ty, tw, th, r, ColorUtil::withAlpha(t.panelBg, a * 0.94f), 4);
        draw::strokeRoundRect(ox, ty, tw, th, r, 0.0008f, ColorUtil::withAlpha(0xFFFFFF1Au, a), 4);
        draw::fillRoundRect(ox + 0.003f, ty + 0.007f, 0.0022f, th - 0.014f, 0.0011f, ColorUtil::withAlpha(bar, a), 2);
        drawTextFont(ts.title.c_str(), ox + 0.010f, ty + 0.006f, 0.0100f, ColorUtil::withAlpha(t.textSelected, a), 0, 2);
        drawTextFont(ts.body.c_str(), ox + 0.010f, ty + 0.021f, 0.0086f, ColorUtil::withAlpha(t.textDim, a), 0, 0);
        curY = ty - gap;
    }
}

void UiRenderer::drawHudPill(const HudSnapshot& hud, const Theme& t) {
    const auto& c = cfg_.cfg();
    // Top-right FPS / frame time / cash watermark pill (all individually toggleable!)
    if (c.showHudPill && (c.showHudFps || c.showHudLatency || (c.showHudCash && hud.walletCash >= 0))) {
        std::string line;
        if (c.showHudFps) {
            char b[24]; std::snprintf(b, sizeof(b), "%.0f FPS", hud.fps);
            line += b;
        }
        if (c.showHudLatency) {
            char b[24]; std::snprintf(b, sizeof(b), "%.1fms", frameMsSmooth_);
            if (!line.empty()) line += "  ·  ";
            line += b;
        }
        if (c.showHudCash && hud.walletCash >= 0) {
            if (!line.empty()) line += "  ·  ";
            line += formatCash(hud.walletCash);
        }
        if (!line.empty()) {
            float sz = 0.0094f;
            float pw = getTextWidthFont(line.c_str(), sz, 2) + 0.022f;
            float ph = 0.025f;
            float px = 1.0f - pw - 0.018f, py = 0.016f;
            draw::fillRoundRect(px, py, pw, ph, ph * 0.42f, glassCol(t.panelBg, c.glassOpacity, 0.88f), 4);
            draw::strokeRoundRect(px, py, pw, ph, ph * 0.42f, 0.0008f, 0xFFFFFF1Au, 4);
            draw::fillCircle(px + 0.008f, py + ph * 0.5f, 0.0026f, t.ok, 10);
            drawTextFont(line.c_str(), px + 0.015f, py + 0.0062f, sz, t.text, 0, 2);
        }
    }

    // Separate bottom-right coordinates pill (matches HTML example!)
    if (c.showHudCoords) {
        char b[64];
        std::snprintf(b, sizeof(b), "X: %.1f   Y: %.1f   Z: %.1f", hud.x, hud.y, hud.z);
        float sz = 0.0092f;
        float pw = getTextWidthFont(b, sz, 2) + 0.018f;
        float ph = 0.024f;
        float px = 1.0f - pw - 0.018f, py = 1.0f - ph - 0.018f;
        draw::fillRoundRect(px, py, pw, ph, ph * 0.42f, glassCol(t.panelBg, c.glassOpacity, 0.86f), 4);
        draw::strokeRoundRect(px, py, pw, ph, ph * 0.42f, 0.0008f, 0xFFFFFF1Au, 4);
        drawTextFont(b, px + pw * 0.5f, py + 0.006f, sz, t.textDim, 1, 2);
    }
}

void UiRenderer::render(const HudSnapshot& hud) {
    if (cleanMode_) return;
    const Theme& t = cfg_.theme();
    drawHudPill(hud, t);
    if (openAnim_ > 0.01f && !welcomeOpen_) {
        if (cfg_.cfg().layoutMode == 0) drawWideFrame(openAnim_, t);
        else drawCompactFrame(openAnim_, t);
    }
    if (welcomeAnim_ > 0.01f) drawWelcomeOverlay(welcomeAnim_, t);
    if (promptOpen_) drawTextPrompt(t);
    drawToasts(0.016f, t);

    // Draw custom crisp pointer cursor whenever menu / welcome / prompt is open so cursor is always visible!
    if ((open_ || welcomeOpen_ || promptOpen_) && cfg_.cfg().mouseEnabled && cfg_.cfg().showCursor && mouseInside_) {
        draw::drawCursor(mouseX_, mouseY_, t.accent);
    }
}

}  // namespace vf
