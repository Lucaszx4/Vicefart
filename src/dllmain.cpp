#include <windows.h>
#include <atomic>
#include <cstdio>
#include <string>
#include "config.h"
#include "data_catalog.h"
#include "drivetrain_lite.h"
#include "features.h"
#include "jobs.h"
#include "main.h"
#include "menu_builder.h"
#include "sandbox_and_builds.h"
#include "story_stats.h"
#include "ui_renderer.h"
#include "vehicle_extras.h"
#include "visuals.h"
#include "wardrobe_and_body.h"
#include "world_hooks.h"
#include "world_life.h"

namespace {

HMODULE g_module = nullptr;
vf::ConfigManager* g_cfg = nullptr;
vf::DataCatalog* g_catalog = nullptr;
vf::UiRenderer* g_ui = nullptr;
vf::Features* g_features = nullptr;
vf::Visuals* g_visuals = nullptr;
vf::VehicleExtras* g_vehExtras = nullptr;
vf::WorldLife* g_worldLife = nullptr;
vf::SandboxAndBuilds* g_extras = nullptr;
vf::StoryStats* g_storyStats = nullptr;
vf::WorldHooks* g_worldHooks = nullptr;
vf::WardrobeAndBody* g_wardrobe = nullptr;
vf::DrivetrainLite* g_drivetrain = nullptr;
vf::MenuBuilder* g_builder = nullptr;

std::atomic<bool> g_stopBlocker{false};
std::atomic<uint32_t> g_blockMask{0};
HANDLE g_blockerThread = nullptr;

// Keeps blockGameInput() active across EVERY rendered game frame between ~26-28 Hz script ticks!
DWORD WINAPI inputBlockerProc(LPVOID) {
    while (!g_stopBlocker.load(std::memory_order_acquire)) {
        uint32_t mask = g_blockMask.load(std::memory_order_acquire);
        if (mask != 0) {
            blockGameInput(mask);
            Sleep(3);
        } else {
            Sleep(12);
        }
    }
    return 0;
}

void stopBlockerThread() {
    g_stopBlocker.store(true, std::memory_order_release);
    if (g_blockerThread) {
        WaitForSingleObject(g_blockerThread, 100);
        CloseHandle(g_blockerThread);
        g_blockerThread = nullptr;
    }
}

std::string moduleDir(HMODULE mod) {
    char path[MAX_PATH] = {};
    GetModuleFileNameA(mod, path, MAX_PATH);
    std::string s(path);
    auto pos = s.find_last_of("\\/");
    return pos == std::string::npos ? "." : s.substr(0, pos);
}

// Runs outside the script fiber: NEVER call natives or menu callbacks here!
// Events are pushed into UiRenderer's mutex-guarded queue and drained on scriptMain's fiber.
void onKeyboard(DWORD key, WORD /*repeats*/, BYTE /*scanCode*/, BOOL /*isExtended*/,
                BOOL /*isWithAlt*/, BOOL wasDownBefore, BOOL isUpNow) {
    if (!g_ui) return;
    bool isDown = (isUpNow == FALSE);
    bool isRepeat = (wasDownBefore != FALSE) && isDown;
    g_ui->enqueueKeyEvent(key, isDown, isRepeat);
}

void onUnload() {
    g_blockMask.store(0, std::memory_order_release);
    stopBlockerThread();
    vf::jobs::stop();
    if (g_ui) g_ui->onUnload();
    if (g_drivetrain) g_drivetrain->onUnload();
    if (g_worldHooks) g_worldHooks->onUnload();
    if (g_extras) g_extras->onUnload();
    if (g_worldLife) g_worldLife->onUnload();
    if (g_features) g_features->onUnload();
    if (g_cfg) g_cfg->save();
}

void workerMain() {
    vf::jobs::workerLoop();
}

void scriptMain() {
    std::string modsDir = moduleDir(g_module);
    std::string baseDir = modsDir + "\\Vicefart";

    vf::ConfigManager cfg;
    vf::DataCatalog catalog;
    vf::UiRenderer ui(cfg);
    vf::Features features(ui);
    vf::Visuals visuals(cfg, ui);
    vf::VehicleExtras vehExtras(cfg, ui);
    vf::WorldLife worldLife(cfg, catalog, ui);
    vf::SandboxAndBuilds extras(cfg, catalog, ui);
    vf::StoryStats storyStats(ui);
    vf::WorldHooks worldHooks(ui);
    vf::WardrobeAndBody wardrobe(cfg, ui);
    vf::DrivetrainLite drivetrain(cfg, ui);
    vf::MenuBuilder builder(cfg, catalog, features, visuals, vehExtras, worldLife,
                            extras, storyStats, worldHooks, wardrobe, drivetrain, ui);

    cfg.init(baseDir);
    if (getHookKey(VH_KEY_RELOAD) == cfg.cfg().openKey) {
        if (setHookKey(VH_KEY_RELOAD, VK_PAUSE)) {
            logLine("[Vicefart] Moved ViceHook reload key from Insert to Pause.");
        } else {
            logLine("[Vicefart] WARNING: could not move ViceHook reload key off menu hotkey.");
        }
    }
    catalog.loadAll(cfg.dataDir(), modsDir, cfg.savedPlacesPath());
    ui.loadFavorites();
    vehExtras.init();
    vehExtras.loadModCatalog(modsDir);
    worldLife.init();
    wardrobe.init();
    builder.buildAll();

    g_cfg = &cfg;
    g_catalog = &catalog;
    g_ui = &ui;
    g_features = &features;
    g_visuals = &visuals;
    g_vehExtras = &vehExtras;
    g_worldLife = &worldLife;
    g_extras = &extras;
    g_storyStats = &storyStats;
    g_worldHooks = &worldHooks;
    g_wardrobe = &wardrobe;
    g_drivetrain = &drivetrain;
    g_builder = &builder;

    std::string readyText = "Vicefart 0.5.6 ready - press " +
        vf::ConfigManager::keyName(cfg.cfg().openKey) + " (or LB+Right)";
    logLine(("[Vicefart] " + readyText).c_str());
    showNotification(readyText.c_str());
    ui.pushToast("Vicefart 0.5.6",
                 "Press " + vf::ConfigManager::keyName(cfg.cfg().openKey) + " or LB+Right to open.",
                 vf::ToastKind::Success, 4.5f);

    if (!g_blockerThread) {
        g_stopBlocker.store(false, std::memory_order_release);
        g_blockerThread = CreateThread(nullptr, 64 * 1024, inputBlockerProc, nullptr, 0, nullptr);
    }

    LARGE_INTEGER freq{}, prev{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prev);

    float fpsSmooth = 60.0f;
    double elapsedSec = 0.0;
    for (;;) {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        float dt = float(double(now.QuadPart - prev.QuadPart) / double(freq.QuadPart));
        prev = now;
        if (dt <= 0.0f || dt > 0.25f) dt = 0.016f;
        elapsedSec += dt;
        float instFps = 1.0f / dt;
        fpsSmooth = fpsSmooth * 0.90f + instFps * 0.10f;

        vf::HudSnapshot hud;
        ui.update(dt, hud);  // Drains queued keys ON script fiber BEFORE ticking features!
        g_blockMask.store(ui.currentBlockMask(), std::memory_order_release);
        features.tick(dt, ui.isOpen());
        storyStats.tick(elapsedSec);
        worldHooks.tick(elapsedSec);
        wardrobe.tick(elapsedSec);
        drivetrain.tick(dt, ui.isOpen());
        vehExtras.tick(dt, elapsedSec, ui.isOpen());
        worldLife.tick(dt, elapsedSec, ui.isOpen());
        extras.tick(dt, elapsedSec, ui.isOpen());
        visuals.tick(dt, elapsedSec);

        features.fillSnapshot(hud, fpsSmooth);
        visuals.render(ui.isOpen(), ui.cleanMode(), hud);
        drivetrain.render(ui.cleanMode());
        worldLife.render(ui.cleanMode());
        extras.render(ui.cleanMode());
        ui.render(hud);

        WAIT(0);
    }
}

}  // namespace

extern "C" __declspec(dllexport) void ViceHookOnLoad() {
    logLine("[Vicefart] Plugin loaded (ViceHookOnLoad).");
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
        scriptRegister(module, scriptMain);
        scriptRegisterAdditionalThread(module, workerMain);
        keyboardHandlerRegister(onKeyboard);
        unloadHandlerRegister(module, onUnload);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_blockMask.store(0, std::memory_order_release);
        g_stopBlocker.store(true, std::memory_order_release);
        vf::jobs::stop();
        if (g_drivetrain) g_drivetrain->onUnload();
        if (g_worldHooks) g_worldHooks->onUnload();
        g_ui = nullptr;
        g_features = nullptr;
        g_visuals = nullptr;
        g_vehExtras = nullptr;
        g_worldLife = nullptr;
        g_extras = nullptr;
        g_storyStats = nullptr;
        g_worldHooks = nullptr;
        g_wardrobe = nullptr;
        g_drivetrain = nullptr;
        g_builder = nullptr;
        g_catalog = nullptr;
        g_cfg = nullptr;
        keyboardHandlerUnregister(onKeyboard);
        scriptUnregister(module);
    }
    return TRUE;
}
