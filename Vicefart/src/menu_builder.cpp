#include "menu_builder.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <windows.h>
#include "main.h"
#include "natives.h"

namespace vf {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool containsCI(const std::string& hay, const std::string& needleLower) {
    if (needleLower.empty()) return true;
    return toLower(hay).find(needleLower) != std::string::npos;
}

const int kOpenKeys[] = { VK_INSERT, VK_F3, VK_F11, VK_F12, VK_HOME, VK_END, VK_MULTIPLY };
const std::vector<std::string> kOpenKeyLabels = { "Insert", "F3", "F11", "F12", "Home", "End", "Num *" };

std::string formatMoney(int64_t v) {
    if (v < 0) return "Unavailable";
    std::string raw = std::to_string(v);
    std::string out;
    int c = 0;
    for (int i = int(raw.size()) - 1; i >= 0; --i) {
        if (c > 0 && c % 3 == 0 && raw[i] != '-') out.push_back(',');
        out.push_back(raw[i]);
        ++c;
    }
    std::reverse(out.begin(), out.end());
    return "$" + out;
}

void addDivider(MenuPage& p, const std::string& label) {
    MenuItem d; d.kind = ItemKind::Divider; d.label = label;
    p.items.push_back(std::move(d));
}

void addAction(MenuPage& p, const std::string& label, const std::string& desc,
               std::function<void()> cb, const std::string& right = "") {
    MenuItem it; it.kind = ItemKind::Action; it.label = label; it.description = desc;
    it.rightText = right; it.onAction = std::move(cb);
    p.items.push_back(std::move(it));
}

void addToggle(MenuPage& p, const std::string& label, const std::string& desc, bool* ptr,
               std::function<void(bool)> cb = nullptr) {
    MenuItem it; it.kind = ItemKind::Toggle; it.label = label; it.description = desc;
    it.boolVal = ptr; it.onToggle = std::move(cb);
    p.items.push_back(std::move(it));
}

void addInt(MenuPage& p, const std::string& label, const std::string& desc, int* ptr,
            int mn, int mx, int step, std::function<void(int)> cb = nullptr) {
    MenuItem it; it.kind = ItemKind::IntSlider; it.label = label; it.description = desc;
    it.intVal = ptr; it.intMin = mn; it.intMax = mx; it.intStep = step;
    it.onInt = std::move(cb);
    p.items.push_back(std::move(it));
}

void addFloat(MenuPage& p, const std::string& label, const std::string& desc, float* ptr,
              float mn, float mx, float step, const std::string& fmt, std::function<void(float)> cb = nullptr) {
    MenuItem it; it.kind = ItemKind::FloatSlider; it.label = label; it.description = desc;
    it.floatVal = ptr; it.floatMin = mn; it.floatMax = mx; it.floatStep = step;
    it.floatFmt = fmt; it.onFloat = std::move(cb);
    p.items.push_back(std::move(it));
}

void addChoice(MenuPage& p, const std::string& label, const std::string& desc, int* ptr,
               const std::vector<std::string>& choices, std::function<void(int)> cb = nullptr) {
    MenuItem it; it.kind = ItemKind::Choice; it.label = label; it.description = desc;
    it.intVal = ptr; it.choices = choices; it.onInt = std::move(cb);
    p.items.push_back(std::move(it));
}

void addSub(MenuPage& p, const std::string& label, const std::string& desc,
            const std::string& target, const std::string& right = "",
            const std::string& badge = "", uint32_t badgeCol = 0) {
    MenuItem it; it.kind = ItemKind::Submenu; it.label = label; it.description = desc;
    it.targetPageId = target; it.rightText = right;
    if (!badge.empty()) { it.badge.text = badge; it.badge.color = badgeCol; }
    p.items.push_back(std::move(it));
}

void addInfo(MenuPage& p, const std::string& label, const std::string& desc,
             std::function<std::string()> fn) {
    MenuItem it; it.kind = ItemKind::Info; it.label = label; it.description = desc;
    it.dynamicRight = std::move(fn);
    p.items.push_back(std::move(it));
}

}  // namespace

MenuBuilder::MenuBuilder(ConfigManager& cfg, DataCatalog& catalog, Features& features,
                         Visuals& visuals, VehicleExtras& vehExtras, WorldLife& worldLife,
                         SandboxAndBuilds& extras, StoryStats& storyStats, WorldHooks& worldHooks,
                         WardrobeAndBody& wardrobe, DrivetrainLite& drivetrain, UiRenderer& ui)
    : cfg_(cfg), catalog_(catalog), features_(features), visuals_(visuals),
      vehExtras_(vehExtras), worldLife_(worldLife), extras_(extras),
      storyStats_(storyStats), worldHooks_(worldHooks), wardrobe_(wardrobe),
      drivetrain_(drivetrain), ui_(ui) {
    for (int i = 0; i < 7; ++i) {
        if (cfg_.cfg().openKey == kOpenKeys[i]) { openKeyChoiceIdx_ = i; break; }
    }
}

void MenuBuilder::turnEverythingOff() {
    auto& st = features_.state();
    st.godMode = false;
    st.fastRegen = false;
    st.infiniteStamina = false;
    st.infiniteFocus = false;
    st.invisible = false;
    st.noRagdoll = false; features_.setNoRagdoll(false);
    st.noVehicleEjection = false; features_.setNoEjection(false);
    st.superRun = false;
    st.superJump = false;
    st.freezePos = false;
    st.noclip = false; features_.setNoclip(false);
    st.neverWanted = false; features_.setNeverWanted(false);
    st.lockWanted = false;
    st.policeIgnore = false; features_.setPoliceIgnore(false);
    st.everyoneIgnore = false; features_.setEveryoneIgnore(false);
    st.vehGodMode = false;
    st.autoRepair = false;
    st.bulletproofTyres = false;
    st.vehGravity = true;
    st.infiniteAmmo = false;
    st.noReload = false;
    st.oneHitKill = false;
    st.impactMode = 0;
    st.freezeWorld = false;
    st.riotMode = false;
    st.pedsFlee = false;
    st.noRandomCops = false;
    st.keepAreaClear = false;
    st.keepWeather = false;
    st.forceField = false;
    st.gravityInverter = false;
    st.lowGravCars = false;
    st.carRain = false;
    st.pedRain = false;
    st.meteorShower = false;
    st.fireTrail = false;
    st.earthquake = false;
    features_.setFreecam(false);
    features_.applyTimeScale(1.0f);
    features_.applyGravity(0);
    visuals_.turnOffAll();
    vehExtras_.turnOffAll();
    worldLife_.turnOffAll();
    extras_.turnOffAll();
    storyStats_.turnOffAll();
    worldHooks_.turnOffAll();
    wardrobe_.turnOffAll();
    drivetrain_.turnOffAll();
    ui_.setCleanMode(false);
    ui_.pushToast("Reset Complete", "All active toggles turned off.", ToastKind::Success);
}

void MenuBuilder::buildAll() {
    ui_.clearPages();
    buildHomePage();
    buildFavoritesPage();
    buildSelfPage();
    buildStoryAndWalletPages();
    buildWardrobeAndBodyPages();
    buildVehiclePage();
    buildDrivetrainPage();
    buildVehicleSpawnerPages();
    buildWeaponPages();
    buildTeleportPages();
    buildWorldPage();
    buildVisualsPage();
    buildNpcPage();
    buildBodyguardsPage();
    buildAnimationsPages();
    buildItemsPages();
    buildHashSpawnerPage();
    buildSpoonerPage();
    buildPedSpawnerPages();
    buildObjectSpawnerPages();
    buildSearchPage();
    buildSettingsPage();
    buildThemePage();
    buildAboutPage();
    buildCreditsPage();

    ui_.setSearchChangedCallback([this](const std::string& q) {
        rebuildSearchResults(q);
    });
    ui_.setRootPage("home");
}

void MenuBuilder::buildHomePage() {
    MenuPage p;
    p.id = "home";
    p.title = "Main Menu";

    addSub(p, "Search All", "Search menu actions, vehicles, weapons, peds, objects, and landmarks.", "search", "", "TAB");
    addSub(p, "Favorites", "Pinned rows (press = on any menu row to pin/unpin).", "favorites",
           std::to_string(ui_.favorites().size()), "PIN");
    addDivider(p, "STORY MODE");
    addSub(p, "Self / Player", "Health, armour, wanted (0-6), heat, super run/jump, noclip, cash, models, anims.", "self");
    addSub(p, "Wardrobe & Body Shape", "6,311 items, live MetaPed, outfits, Wear by Hash, and 36 body sliders.", "wardrobe", "6311", "NEW", 0x3DF5A8FF);
    addSub(p, "Jason & Lucia / Economy", "Criminal profile, relationship meter, training levels, exact wallet & BuckMe.", "story_stats", "", "NEW", 0xFFD166FF);
    addSub(p, "Weapons", "130 weapons, 4 loadouts, ammo, no reload, aim assist, and 5 impact gun modes.", "weapons",
           std::to_string(catalog_.weapons().size()));
    addSub(p, "Vehicle", "Spawn, mod shop, saved builds, Auto Drive, fuel, paint, grip, siren, boosts.", "vehicle",
           std::to_string(catalog_.vehicles().size()));
    addSub(p, "Teleport", "Safe waypoint warp, custom XYZ, undo, saved places, and landmarks.", "teleport",
           std::to_string(catalog_.locations().size()));
    addSub(p, "World & Weather", "Clock, date, 168 weathers, Fix Game Weather, clear area, riot, map reveal.", "world");
    addSub(p, "Spawners & Items", "Peds, objects, 1,627 story items, bodyguards, and Hash Spawner.", "peds",
           std::to_string(catalog_.peds().size() + catalog_.objects().size()));
    addSub(p, "NPC Inspector", "Scan, mark, teleport, command, recruit, or play as nearby NPCs.", "npc");
    addSub(p, "Visuals & ESP", "Ped/Vehicle ESP, waypoint pin, crosshair, 2D radar, speedometer, hide capture.", "visuals", "", "ESP", 0x2CE6FFFF);
    addSub(p, "Spooner Mode", "Free-cam object/ped/vehicle placement, grab, rotate, freeze, and clone.", "spooner", "", "EDIT");
    addSub(p, "Sandbox Toys (22)", "Tornado, Black Hole, Vehicle Gun, Telekinesis, Super Punch, Meteors, & more.", "sandbox", "", "FUN", 0xFF9F45FF);
    addSub(p, "Creator & Camera", "Freecam, First Person (FOV), Ghost Observer, clean recording mode.", "freecam");
    addDivider(p, "INTERFACE");
    addSub(p, "Theme Studio", "Built-in neon palettes or custom .ini themes.", "themes",
           cfg_.theme().name, "UI", 0x2CE6FFFF);
    addSub(p, "Settings", "Hotkeys, layout, HUD pill, mouse, gamepad, Turn Everything Off.", "settings");
    addSub(p, "About & Runtime", "ViceHook version, build check, native count, and loaded catalogs.", "about");
    addSub(p, "Credits", "Made by @lucasrrra (Discord) & Gemini Helium Xhigh, plus open-source credits.", "credits", "@lucasrrra");

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildFavoritesPage() {
    MenuPage p;
    p.id = "favorites";
    p.title = "Favorites";
    p.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        if (ui_.favorites().empty()) {
            addInfo(pg, "No pinned rows yet", "Highlight any menu row and press = to pin it here.", []() { return "0"; });
            return;
        }
        for (size_t i = 0; i < ui_.favorites().size(); ++i) {
            const auto& fv = ui_.favorites()[i];
            std::string pid = fv.first, lbl = fv.second;
            addAction(pg, lbl, "Jump to page '" + pid + "' (press = on original row to unpin).", [this, pid, lbl]() {
                if (MenuPage* target = ui_.findPage(pid)) {
                    for (int k = 0; k < int(target->items.size()); ++k) {
                        if (target->items[k].label == lbl) {
                            target->selected = k;
                            break;
                        }
                    }
                    ui_.openPage(pid);
                }
            }, pid);
        }
    };
    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildSelfPage() {
    auto& st = features_.state();

    // Wanted & Heat subpage
    MenuPage wp;
    wp.id = "self_wanted";
    wp.title = "Wanted Level & Heat";
    addAction(wp, "Clear Wanted Level", "Holds cap at 0 for 1 s so active police drop the chase.", [this]() {
        features_.clearWantedFull();
    }, "CLEAR");
    addToggle(wp, "Never Wanted", "Disables and clears wanted level continuously.", &st.neverWanted,
              [this](bool on) { features_.setNeverWanted(on); });
    addInt(wp, "Wanted Stars (0-6)", "6 stars enables the story 6-star cap automatically.",
           &st.wantedLevel, 0, 6, 1, [this](int v) { features_.applyWantedLevel(v); });
    addToggle(wp, "Lock Wanted Level", "Re-applies the chosen star level if it changes.", &st.lockWanted);
    addToggle(wp, "Police Ignore You", "Stops cops targeting you and calms nearby officers.", &st.policeIgnore,
              [this](bool on) { features_.setPoliceIgnore(on); });
    addToggle(wp, "Everyone Ignores You", "Stops NPCs targeting you and calms nearby attackers.", &st.everyoneIgnore,
              [this](bool on) { features_.setEveryoneIgnore(on); });
    addDivider(wp, "POLICE HEAT (1.0.2.1)");
    addInfo(wp, "Heat Status", "Last heat-record scan result.", [this]() { return extras_.heatStatus(); });
    addAction(wp, "Clear Police Heat", "Scans private memory on worker fiber and clears heat tier records.",
              [this]() { extras_.clearHeatNow(); }, "1.0.2.1");
    addAction(wp, "Clear All Heat Icons", "Wipes clothing, appearance, and vehicle description icons.",
              [this]() { extras_.toggleHeatIcons(true, true, true); });
    addAction(wp, "Clear Clothing Icon", "Clears police clothing description.",
              [this]() { extras_.toggleHeatIcons(true, false, false); });
    addAction(wp, "Clear Vehicle Icon", "Clears police vehicle description.",
              [this]() { extras_.toggleHeatIcons(false, false, true); });
    ui_.registerPage(std::move(wp));

    // Model changer subpage
    MenuPage mc;
    mc.id = "self_models";
    mc.title = "Model Changer";
    addAction(mc, "Restore Original Character", "Switches control back to your original story ped.", [this]() {
        features_.restoreOriginalCharacter();
    }, "SAFE");
    addDivider(mc, "CATEGORIES");
    for (const auto& cat : catalog_.categoriesOf(catalog_.peds())) {
        std::string pid = "mdl_cat_" + cat;
        int cnt = 0;
        MenuPage sub;
        sub.id = pid;
        sub.title = "Become: " + cat;
        for (const auto& e : catalog_.peds()) {
            if (e.category != cat) continue;
            ++cnt;
            uint64_t k = e.key; std::string nm = e.display;
            addAction(sub, e.display, "Switch player control into " + e.name + " (original ped kept hidden).",
                      [this, k, nm]() { features_.becomePedModel(k, nm); }, e.name);
        }
        ui_.registerPage(std::move(sub));
        addSub(mc, cat, "Become models in " + cat + ".", pid, std::to_string(cnt));
    }
    ui_.registerPage(std::move(mc));

    // Main Self page
    MenuPage p;
    p.id = "self";
    p.title = "Self / Player";

    addAction(p, "Heal & Fill Vitals", "Restores max health, stamina, and all 6 ped vitals.", [this]() { features_.healPlayer(); }, "INSTANT");
    addAction(p, "Give Armour Vest", "Applies standard_player_armour profile and fills vital 1.", [this]() { features_.giveArmourVest(); }, "ARMOUR");
    addInfo(p, "Armour Readout", "Current armour vital (vital 1).", [this]() { return features_.armourText(); });
    addAction(p, "Clean Player", "Removes dirt, wetness, and recent damage decals.", [this]() { features_.cleanPlayer(); });
    addSub(p, "Animations & Scenarios", "1,424 game scenario animations across 19 groups.", "animations", "1424");
    addSub(p, "Wardrobe & Body Shape", "Live MetaPed clothing (6,311 items), outfits, and 36 body sliders.", "wardrobe", "6311");
    addSub(p, "Jason & Lucia / Economy", "Criminal profile, relationship, training levels, exact wallet & BuckMe.", "story_stats");
    addToggle(p, "Sprint Indoors (1.0.2.1)", "Uses default gait inside interiors (config flag 535).",
              &worldHooks_.state().indoorSprint, [this](bool on) { worldHooks_.setIndoorSprint(on); });

    addDivider(p, "PROTECTION & WANTED");
    addToggle(p, "God Mode", "Invincible + cannot be damaged.", &st.godMode);
    addToggle(p, "Fast Health Regeneration", "Waits 1.5 s after damage, then refills 4% every 0.5 s.", &st.fastRegen);
    addToggle(p, "Infinite Stamina", "Keeps stamina full and depletion at 0.", &st.infiniteStamina);
    addToggle(p, "Infinite Focus Ability", "Recharges special ability slot 0 every 0.25 s.", &st.infiniteFocus);
    addToggle(p, "No Ragdoll", "Blocks ragdoll flags and player impacts every frame.", &st.noRagdoll,
              [this](bool on) { features_.setNoRagdoll(on); });
    addToggle(p, "No Vehicle Ejection", "Stops being thrown off bikes/bicycles on crash.", &st.noVehicleEjection,
              [this](bool on) { features_.setNoEjection(on); });
    addSub(p, "Wanted Level & Police Heat", "0-6 stars, clear wanted, clear heat & icons, ignore toggles.", "self_wanted");

    addDivider(p, "MOVEMENT & LOOK");
    addToggle(p, "Super Run", "Move-rate override + feed-forward sprint force controller.", &st.superRun);
    addFloat(p, "Run Speed Multiplier", "1.0x to 5.0x on-ground sprint boost.", &st.runSpeedMul, 1.0f, 5.0f, 0.1f, "%.1fx");
    addToggle(p, "Super Jump", "Shapes your jump to Jump Height with safe landing protection.", &st.superJump);
    addFloat(p, "Jump Height", "Target super jump apex height in meters.", &st.jumpHeight, 2.0f, 50.0f, 1.0f, "%.0f m");
    addToggle(p, "Jump Forward (45 deg)", "Launches forward as fast as upward on super jump.", &st.jumpForward);
    addToggle(p, "Explosive Landing", "Blasts at your feet when landing a super jump.", &st.explosiveLanding);
    addToggle(p, "Invisible", "Hides the player ped model.", &st.invisible);
    addToggle(p, "Freeze Position", "Locks player entity in place.", &st.freezePos);
    addToggle(p, "Noclip / Free-Fly", "Fly anywhere (WASD + Space/Ctrl, Shift x4, Alt x0.25).", &st.noclip,
              [this](bool on) { features_.setNoclip(on); });
    addFloat(p, "Noclip Speed", "Base speed 10 m/s multiplied by this.", &st.noclipSpeed, 0.25f, 8.0f, 0.25f, "%.2fx");
    addInt(p, "Noclip Transparency", "0% solid to 100% invisible while flying.", &st.noclipAlphaPct, 0, 100, 10);
    addSub(p, "Model Changer", "Become any ped/animal and restore your story character.", "self_models");

    addDivider(p, "STORY CASH");
    addInfo(p, "Wallet Cash", "Carried wallet balance.", [this]() { return formatMoney(features_.moneyAmount(VH_MONEY_WALLET)); });
    addInfo(p, "Stash Balance", "Story stash balance.", [this]() { return formatMoney(features_.moneyAmount(VH_MONEY_STASH)); });
    addInfo(p, "BuckMe Checking", "Bank checking balance.", [this]() { return formatMoney(features_.moneyAmount(VH_MONEY_CHECKING)); });
    addAction(p, "Add $10,000 Wallet", "Adds $10,000 via ViceHook moneyAdd.", [this]() { features_.addCash(10000); });
    addAction(p, "Add $100,000 Wallet", "Adds $100,000 via ViceHook moneyAdd.", [this]() { features_.addCash(100000); });
    addAction(p, "Deposit $100,000 BuckMe", "Deposits $100,000 into BuckMe Checking.", [this]() { features_.addBankCash(100000); });
    addAction(p, "Deposit $1,000,000 BuckMe", "Deposits $1,000,000 into BuckMe Checking.", [this]() { features_.addBankCash(1000000); });
    addAction(p, "Custom Wallet Amount...", "Type any amount to add to wallet.", [this]() {
        ui_.openTextPrompt("Add cash to wallet ($):", "20000", [this](const std::string& t) {
            int64_t amt = std::strtoll(t.c_str(), nullptr, 10);
            if (amt > 0) features_.addCash(amt);
        }, 16);
    });
    addAction(p, "Run playercash Cheat", "Runs built-in story playercash cheat.", [this]() { features_.runStoryCashCheat(); }, "CHEAT");

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildVehiclePage() {
    auto& st = features_.state();
    auto& ve = vehExtras_.state();

    // Auto Drive subpage
    MenuPage ad;
    ad.id = "veh_autodrive";
    ad.title = "Auto Drive";
    addInfo(ad, "Status", "Current autopilot state.", [this]() { return vehExtras_.autoDriveStatus(); });
    addAction(ad, "Drive to Waypoint", "Follows GPS route (or boat/heli/plane pilot task).",
              [this]() { vehExtras_.startAutoDriveWaypoint(); }, "GO");
    addAction(ad, "Cruise Around (Wander)", "Autopilot drives randomly at chosen speed & style.",
              [this]() { vehExtras_.startAutoDriveWander(); });
    addAction(ad, "Stop Auto Drive", "Hands steering immediately back to you.",
              [this]() { vehExtras_.stopAutoDrive(); }, "STOP");
    addChoice(ad, "Driving Style", "Calm obeys lights; Off-Road cuts directly across fields.",
              &ve.autoDriveStyle, VehicleExtras::autoDriveStyles());
    addInt(ad, "Cruise Speed (km/h)", "Target autopilot speed.", &ve.autoDriveSpeedKmh, 30, 200, 10);
    ui_.registerPage(std::move(ad));

    // Mod Shop subpage
    MenuPage ms;
    ms.id = "veh_modshop";
    ms.title = "Mod Shop & Paint";
    ms.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        auto& vex = vehExtras_.state();
        addAction(pg, "Full Upgrade (Auto)", "Installs top Stage/Level/Turbo/Race parts + tune.",
                  [this]() { vehExtras_.fullUpgradeCurrent(); }, "MAX");
        addChoice(pg, "Paint Preset", "Applies classic paint preset to current vehicle.",
                  &vex.paintColorIdx, VehicleExtras::paintPresetNames(),
                  [this](int i) { vehExtras_.applyPaintPreset(i); });
        addToggle(pg, "Rainbow Paint Cycle", "Cycles paint presets live while driving.", &vex.rainbowPaint);
        addFloat(pg, "Dirt Level", "0 clean to 15 filthy.", &vex.dirtLevel, 0.0f, 15.0f, 1.0f, "%.0f",
                 [this](float d) { vehExtras_.applyDirtLevel(d); });
        addAction(pg, "Remove Factory Tracker", "Strips known tracker parts from current car.",
                  [this]() { vehExtras_.removeTrackers(); });
        addSub(pg, "Installed Parts (Remove)", "View and remove parts currently on this vehicle.", "veh_installed");
        addDivider(pg, "COMPATIBLE PARTS");
        auto parts = vehExtras_.compatiblePartsForCurrent();
        if (parts.empty()) {
            addInfo(pg, "Enter a vehicle to load parts", "Reads Kerosene/vehicle_parts.txt automatically.", []() { return "N/A"; });
        } else {
            for (const auto& pt : parts) {
                uint32_t h = pt.hash; std::string nm = pt.name;
                addAction(pg, nm, "Install part via ViceHook addVehiclePart.", [this, h, nm]() {
                    vehExtras_.addPartToCurrent(h, nm);
                }, "FIT");
            }
        }
    };
    ui_.registerPage(std::move(ms));

    MenuPage inst;
    inst.id = "veh_installed";
    inst.title = "Installed Parts";
    inst.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        auto parts = vehExtras_.installedPartsCurrent();
        if (parts.empty()) {
            addInfo(pg, "No installed parts reported", "Try inside a modded vehicle.", []() { return "0"; });
            return;
        }
        for (const auto& pt : parts) {
            uint32_t h = pt.hash; std::string nm = pt.name;
            addAction(pg, nm, "Click to remove this part.", [this, h, nm]() {
                vehExtras_.removePartFromCurrent(h, nm);
                ui_.requestPageRebuild("veh_installed");
            }, "REM");
        }
    };
    ui_.registerPage(std::move(inst));

    // Saved Vehicles subpage
    MenuPage sv;
    sv.id = "veh_saved";
    sv.title = "Saved Vehicles";
    sv.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        addAction(pg, "+ Save Current Vehicle Build", "Saves model key and installed parts to saved_vehicles.ini.", [this]() {
            ui_.openTextPrompt("Build name:", "My Ride", [this](const std::string& nm) {
                vehExtras_.saveCurrentVehicle(nm);
            }, 32);
        }, "SAVE");
        addDivider(pg, "SAVED BUILDS");
        const auto& list = vehExtras_.savedVehicles();
        if (list.empty()) {
            addInfo(pg, "None saved yet", "Save your current vehicle above.", []() { return "0"; });
        }
        for (size_t i = 0; i < list.size(); ++i) {
            const auto& e = list[i];
            addAction(pg, "Spawn: " + e.name, "Spawns build with " + std::to_string(e.parts.size()) + " saved part(s).",
                      [this, i]() { vehExtras_.spawnSavedVehicle(i); }, std::to_string(e.parts.size()) + "p");
            addAction(pg, "Delete: " + e.name, "Removes this build from saved_vehicles.ini.",
                      [this, i]() { vehExtras_.deleteSavedVehicle(i); }, "DEL");
        }
    };
    ui_.registerPage(std::move(sv));

    // Main Vehicle page
    MenuPage p;
    p.id = "vehicle";
    p.title = "Vehicle";

    addSub(p, "Vehicle Spawner", "Browse all vehicle categories and spawn clear of current car.", "veh_cats",
           std::to_string(catalog_.vehicles().size()), "LIST");
    addSub(p, "Mod Shop & Paint", "Parts catalog, Full Upgrade, Paint presets, Rainbow, Dirt, Trackers.", "veh_modshop", "", "MOD");
    addSub(p, "Saved Vehicles", "Save, spawn, and delete full modded vehicle builds.", "veh_saved",
           std::to_string(vehExtras_.savedVehicles().size()));
    addSub(p, "Auto Drive", "GPS route autopilot to waypoint, wander, boat/heli/plane pilot.", "veh_autodrive",
           vehExtras_.autoDriveStatus());
    addSub(p, "Drivetrain & Manual Gearbox", "Real 1.0.2.1 manual transmission, RPM/gear HUD, range/splitter.", "veh_drivetrain",
           drivetrain_.statusText());
    addToggle(p, "Spawn Inside", "Automatically place player in driver seat.", &st.spawnInside);
    addToggle(p, "Delete Previous Spawn", "Removes the last spawned vehicle after new one appears.", &st.deletePreviousVeh);

    addDivider(p, "CARE & PROTECTION");
    addAction(p, "Repair & Wash", "Fully repairs engine/body and resets dirt to 0.", [this]() { features_.repairVehicle(); });
    addToggle(p, "Auto Repair", "Only repairs when actually damaged.", &st.autoRepair);
    addToggle(p, "Vehicle God Mode", "Invincible and immune to damage.", &st.vehGodMode);
    addToggle(p, "Bulletproof Tyres", "Prevents tyre bursts on active vehicle.", &st.bulletproofTyres);
    addToggle(p, "Engine Fireproof", "Disables engine fires.", &ve.engineFireProof, [this](bool) { vehExtras_.applyCarProtectionFlags(); });
    addToggle(p, "Tank Fireproof", "Disables petrol tank fires.", &ve.tankFireProof, [this](bool) { vehExtras_.applyCarProtectionFlags(); });
    addToggle(p, "No Explode On Contact", "Disables contact explosions.", &ve.noExplodeContact, [this](bool) { vehExtras_.applyCarProtectionFlags(); });
    addToggle(p, "Lock Doors", "Locks or unlocks vehicle doors.", &st.vehDoorsLocked,
              [this](bool v) { features_.setDoorsLocked(v); });
    addAction(p, "Open All Doors", "Opens doors 0-5.", [this]() { vehExtras_.openAllDoors(); });
    addAction(p, "Shut All Doors", "Closes all doors.", [this]() { vehExtras_.shutAllDoors(); });
    addAction(p, "Roll Down Windows", "Rolls down all windows.", [this]() { vehExtras_.rollDownAllWindows(); });
    addAction(p, "Engine On", "Starts vehicle engine immediately.", [this]() { features_.toggleEngine(true); });
    addAction(p, "Engine Off", "Shuts off vehicle engine.", [this]() { features_.toggleEngine(false); });
    addAction(p, "Flip Upright", "Lifts and levels active vehicle.", [this]() { features_.flipVehicle(); });
    addAction(p, "Delete Current Vehicle", "Deletes your current vehicle.", [this]() { features_.deleteCurrentVehicle(); });

    addDivider(p, "PERFORMANCE, BOOST & FUEL");
    addAction(p, "Apply Street Tune", "Sets Power x5, Top +40%, Grip 2.5x, Brake 3x, bulletproof tyres.",
              [this]() { features_.maxUpgradeHint(); }, "MAX");
    addChoice(p, "Engine Power", "Cheat engine power multiplier (x1 to x50).", &st.vehPowerIdx, Features::powerNames());
    addInt(p, "Top Speed Boost (%)", "Applies MODIFY_VEHICLE_TOP_SPEED percent boost.",
           &st.vehTopSpeedPct, 0, 200, 10, [this](int) { features_.applyTopSpeed(); });
    addFloat(p, "Grip (Downforce)", "Aero downforce pushing road vehicles into the road.",
             &st.vehGrip, 1.0f, 5.0f, 0.25f, "%.2fx");
    addChoice(p, "Brake Power", "Adds extra braking force while slowing down.", &st.vehBrakeIdx, Features::brakeNames());
    addAction(p, "Vehicle Jump!", "Hops active road vehicle straight upward.", [this]() { features_.triggerVehicleJump(); }, "HOP");
    addFloat(p, "Vehicle Jump Height", "Target jump height in meters (1-10 m).", &st.vehJumpHeight, 1.0f, 10.0f, 0.5f, "%.1f m");
    addToggle(p, "Horn Boost (Hold E)", "Boosts forward while holding horn key E.", &ve.hornBoost);
    addToggle(p, "Rocket Boost (Hold LShift)", "Turbo boost while holding Left Shift.", &ve.rocketBoost);
    addAction(p, "Forward Boost (+40 m/s)", "Applies instant forward speed.", [this]() { features_.boostVehicleForward(40.0f); });
    addToggle(p, "Vehicle Gravity", "Disable for zero-gravity driving.", &st.vehGravity);
    addAction(p, "Fit Police Siren Parts", "Adds the 4 shared police siren parts via addVehiclePart.",
              [this]() { features_.fitPoliceSirenParts(); }, "MOD");
    addToggle(p, "Siren Without Driver", "Keeps siren active after exiting vehicle.", &ve.sirenNoDriver, [this](bool) { vehExtras_.applyCarProtectionFlags(); });
    addToggle(p, "Muted Siren", "Lights only, silent horn/siren.", &ve.mutedSiren, [this](bool) { vehExtras_.applyCarProtectionFlags(); });
    addToggle(p, "Fuel Simulation", "Enables simulated fuel gauge (engine stalls at 0%).", &ve.fuelEnabled);
    addToggle(p, "Infinite Fuel", "Keeps simulated tank at 100%.", &ve.infiniteFuel);
    addAction(p, "Refuel Now", "Refills simulated fuel tank to 100%.", [this]() { vehExtras_.refuel(); });
    addInfo(p, "Fuel Remaining", "Current simulated fuel level.", [this]() {
        char b[24]; std::snprintf(b, sizeof(b), "%.0f%%", vehExtras_.state().fuelPct); return std::string(b);
    });

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildVehicleSpawnerPages() {
    MenuPage cats;
    cats.id = "veh_cats";
    cats.title = "Vehicle Spawner";

    for (const auto& cat : catalog_.categoriesOf(catalog_.vehicles())) {
        std::string pid = "veh_cat_" + cat;
        int count = 0;
        MenuPage sub;
        sub.id = pid;
        sub.title = cat;
        for (const auto& v : catalog_.vehicles()) {
            if (v.category != cat) continue;
            ++count;
            uint64_t k = v.key; std::string lbl = v.display;
            addAction(sub, v.display, "Spawn " + v.name + " clear of current vehicle.",
                      [this, k, lbl]() { features_.spawnVehicleByKey(k, lbl); }, v.name);
            auto& pv = sub.items.back().preview;
            pv.kind = PreviewKind::Vehicle;
            pv.modelName = v.name;
            pv.title = v.display;
            pv.category = v.category;
            pv.desc = "Game studio preview via ViceHook UI texture store.";
            pv.hash = v.key;
        }
        ui_.registerPage(std::move(sub));
        addSub(cats, cat, "Spawn vehicles in " + cat + ".", pid, std::to_string(count));
    }
    ui_.registerPage(std::move(cats));
}

void MenuBuilder::buildWeaponPages() {
    MenuPage p;
    p.id = "weapons";
    p.title = "Weapons";
    auto& st = features_.state();
    auto& vs = visuals_.state();

    addAction(p, "Refill Current Ammo", "Refills ammo in the weapon currently equipped.", [this]() { features_.refillAllAmmo(); });
    addToggle(p, "Infinite Ammo", "Periodically tops up current weapon ammo.", &st.infiniteAmmo);
    addToggle(p, "No Reload (Inf Clip)", "Keeps magazine full without reloading.", &st.noReload);
    addToggle(p, "One-Hit Kill", "Any shot landing on a ped kills it immediately.", &st.oneHitKill);
    addChoice(p, "Impact Gun Mode", "Effect applied where your shots land.", &st.impactMode, Features::impactNames());
    addFloat(p, "Explosion Size", "Radius scale for Explosive Gun.", &st.explosionSize, 0.5f, 5.0f, 0.5f, "%.1fx");
    addToggle(p, "Explosion Sound", "Audible blast for Explosive Gun.", &st.explosionSound);

    addDivider(p, "AIM ASSIST (OFFLINE)");
    addToggle(p, "Silent Aim Assist", "Redirects shots to the target inside your FOV circle (bullet or direct hit).", &vs.aimAssist);
    addChoice(p, "Aim Mode", "Bullet fires a real bullet with 0.15s health fallback; Direct Hit applies damage immediately.", &vs.aimMode, Visuals::aimModeNames());
    addChoice(p, "Aim Part", "Head shots deal 2x damage.", &vs.aimPart, Visuals::aimPartNames());
    addChoice(p, "Target Filter", "Choose Hostile Only or All Living Peds.", &vs.aimFilter, Visuals::aimFilterNames());
    addInt(p, "FOV Radius (%)", "Circle radius as % of screen height (3-35).", &vs.aimFovPct, 3, 35, 1);
    addInt(p, "Max Distance (m)", "Maximum lock range.", &vs.aimMaxDist, 20, 250, 10);
    addInt(p, "Damage Per Shot", "Base damage (Head = 2x).", &vs.aimDamage, 20, 500, 20);
    addToggle(p, "Line-of-Sight Check", "Checks up to 3 nearest targets for walls.", &vs.aimLos);
    addToggle(p, "Show FOV Circle", "Draws crisp circle around crosshair whenever a gun is held.", &vs.aimDrawFov);
    addToggle(p, "Circle Only While Aiming", "Off = always visible with a gun (prevents flicker).", &vs.aimOnlyWhileAiming);
    addToggle(p, "Show Lock Box & Line", "Draws lock square and dotted line to active target.", &vs.aimDrawLock);
    addInfo(p, "Locked Target", "Current silent-aim lock.", [this]() { return visuals_.aimLockedSummary(); });

    addDivider(p, "LOADOUT PRESETS");
    const auto& lns = Features::loadoutNames();
    for (int i = 0; i < int(lns.size()); ++i) {
        addAction(p, "Loadout: " + lns[i], "Gives and fills the " + lns[i] + " story loadout.",
                  [this, i]() { features_.applyLoadout(i); }, "SET");
    }

    addDivider(p, "ALL WEAPONS (130 CATALOG)");
    for (const auto& cat : catalog_.weaponCategories()) {
        std::string pid = "wpn_cat_" + cat;
        int count = 0;
        MenuPage sub;
        sub.id = pid;
        sub.title = cat;
        for (const auto& w : catalog_.weapons()) {
            if (w.category != cat) continue;
            ++count;
            uint32_t h = w.hash; std::string nm = w.name;
            addAction(sub, w.name, w.desc, [this, h, nm]() { features_.giveWeaponByHash(h, nm); }, w.meta);
            auto& pv = sub.items.back().preview;
            pv.kind = PreviewKind::Weapon;
            pv.title = w.name;
            pv.category = w.category;
            pv.meta = w.meta;
            pv.desc = w.desc;
            pv.hash = w.hash;
        }
        ui_.registerPage(std::move(sub));
        addSub(p, cat, "Give weapons in " + cat + ".", pid, std::to_string(count));
    }

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildTeleportPages() {
    MenuPage p;
    p.id = "teleport";
    p.title = "Teleport";

    addAction(p, "Teleport to Waypoint", "Streams collision across height steps and lands safely on ground/water.",
              [this]() { features_.teleportToWaypoint(); }, "SAFE");
    addAction(p, "Teleport to Custom XYZ...", "Enter X, Y, Z coordinates (or X, Y for auto ground).",
              [this]() { extras_.promptCustomTeleport(); }, "XYZ");
    addAction(p, "Undo Last Teleport", "Returns to your previous location before the last warp.",
              [this]() { features_.undoLastTeleport(); }, "UNDO");
    addAction(p, "Nudge Forward +10 m", "Moves 10 meters ahead.", [this]() { features_.nudgeForward(10.0f); });
    addAction(p, "Nudge Forward +25 m", "Moves 25 meters ahead.", [this]() { features_.nudgeForward(25.0f); });
    addAction(p, "Move Up +10 m", "Raises entity by 10 meters.", [this]() { features_.nudgeVertical(10.0f); });
    addAction(p, "Move Down -5 m", "Lowers entity by 5 meters.", [this]() { features_.nudgeVertical(-5.0f); });

    addDivider(p, "SAVED PLACES");
    addSub(p, "Saved Locations", "Save current coordinates by name, warp back, or delete.", "tp_saved");

    MenuPage saved;
    saved.id = "tp_saved";
    saved.title = "Saved Locations";
    saved.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        addAction(pg, "+ Save Current Position...", "Name and save current XYZ to saved_places.ini.", [this]() {
            Vector3 c = features_.currentCoords();
            char defName[64];
            std::snprintf(defName, sizeof(defName), "Spot #%zu", catalog_.savedPlaces().size() + 1);
            ui_.openTextPrompt("Name this location:", defName, [this, c](const std::string& nm) {
                catalog_.savePlace(nm.empty() ? "Saved Spot" : nm, c.x, c.y, c.z);
                ui_.pushToast("Saved Place", nm, ToastKind::Success);
                ui_.requestPageRebuild("tp_saved");
            }, 32);
        }, "SAVE");
        for (size_t i = 0; i < catalog_.savedPlaces().size(); ++i) {
            const auto& l = catalog_.savedPlaces()[i];
            char pb[64];
            std::snprintf(pb, sizeof(pb), "%.0f, %.0f, %.0f", l.x, l.y, l.z);
            float lx = l.x, ly = l.y, lz = l.z; std::string nm = l.name;
            addAction(pg, l.name, "Teleport to exact saved coordinates.", [this, lx, ly, lz, nm]() {
                features_.teleportSafe(lx, ly, lz, nm, false);
            }, pb);
            addAction(pg, "Delete: " + l.name, "Removes this saved location.", [this, i, nm]() {
                catalog_.deletePlace(i);
                ui_.pushToast("Deleted Place", nm, ToastKind::Info);
                ui_.requestPageRebuild("tp_saved");
            }, "DEL");
        }
    };
    ui_.registerPage(std::move(saved));

    auto regions = catalog_.locationRegions();
    if (!regions.empty()) {
        addDivider(p, "LANDMARK REGIONS");
        for (const auto& reg : regions) {
            std::string pid = "tp_reg_" + reg;
            int cnt = 0;
            MenuPage sub;
            sub.id = pid;
            sub.title = reg;
            for (const auto& l : catalog_.locations()) {
                if (l.region != reg) continue;
                ++cnt;
                float lx = l.x, ly = l.y, lz = l.z; std::string nm = l.name;
                addAction(sub, l.name, "Safe ground-probe teleport to " + l.name + " (" + l.region + ").",
                          [this, lx, ly, lz, nm]() { features_.teleportSafe(lx, ly, lz, nm, true); }, l.category);
            }
            ui_.registerPage(std::move(sub));
            addSub(p, reg, "Landmarks in " + reg + ".", pid, std::to_string(cnt));
        }
    }

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildWorldPage() {
    auto& st = features_.state();
    auto& ex = extras_.state();

    // Weather subpage with all 168 GTA VI weather types + Fix Game Weather
    MenuPage wpage;
    wpage.id = "world_weather";
    wpage.title = "Weather (168 Types)";
    addToggle(wpage, "Fix Game Weather (1.0.2.1)", "Patches timed weather lock + releases stuck free-roam weather.",
              &ex.fixGameWeather, [this](bool on) { extras_.setFixGameWeather(on); });
    addInfo(wpage, "Weather Fix Status", "Byte-verified 1.0.2.1 check status.", [this]() { return extras_.fixWeatherStatus(); });
    addToggle(wpage, "Keep Selected Weather", "Re-applies the active weather every 2 s.", &st.keepWeather);
    addAction(wpage, "Clear Weather Override", "Returns weather control to the game cycle.", [this]() { features_.clearWeather(); });
    addChoice(wpage, "Rain Modifier", "Applies GTA VI w_mod_precip_* timecycle rain module.", &st.rainIdx,
              Features::rainNames(), [this](int i) { features_.applyRain(i); });
    addChoice(wpage, "Wind Speed", "Sets wind override speed.", &st.windIdx,
              Features::windNames(), [this](int i) { features_.applyWind(i); });
    addChoice(wpage, "Snow (Hail Drops)", "Switches weather + w_mod_misc_hail falling flakes.", &st.snowIdx,
              Features::snowNames(), [this](int i) { features_.applySnow(i); });
    addDivider(wpage, "WEATHER GROUPS");
    const char* const kWGroups[] = {"Main", "Classic", "Winter", "Spring", "Summer", "Autumn", "Mission"};
    for (int g = 0; g < 7; ++g) {
        auto list = Features::weatherTypes(g);
        if (list.empty()) continue;
        std::string pid = "wgrp_" + std::to_string(g);
        MenuPage sub;
        sub.id = pid;
        sub.title = std::string(kWGroups[g]) + " Weather";
        for (const auto& wt : list) {
            const char* wid = wt.id; const char* wlbl = wt.label;
            addAction(sub, wt.label, std::string("Force weather ") + wt.id + " immediately.",
                      [this, wid, wlbl]() { features_.setWeatherById(wid, wlbl); }, wt.id);
        }
        ui_.registerPage(std::move(sub));
        addSub(wpage, kWGroups[g], std::string("Browse ") + kWGroups[g] + " weather types.", pid, std::to_string(list.size()));
    }
    ui_.registerPage(std::move(wpage));

    // Sandbox subpage (22 toys!)
    MenuPage sbx;
    sbx.id = "sandbox";
    sbx.title = "Sandbox Toys (22)";
    addAction(sbx, "Trigger Shockwave", "Pushes nearby peds & vehicles away radially.", [this]() { features_.triggerShockwave(); }, "BOOM");
    addFloat(sbx, "Shockwave Radius", "Meters around player.", &st.shockwaveRadius, 5.0f, 60.0f, 1.0f, "%.0f m");
    addFloat(sbx, "Shockwave Strength", "Launch impulse strength.", &st.shockwaveStrength, 10.0f, 120.0f, 5.0f, "%.0f");
    addDivider(sbx, "AURA & PHYSICS TOYS");
    addToggle(sbx, "Tornado Funnel", "Spawns a wandering vortex spinning cars and peds skyward.", &ex.tornado);
    addToggle(sbx, "Black Hole (Aim Point)", "Pulls and swallows non-mission entities ahead of camera.", &ex.blackHole);
    addToggle(sbx, "Telekinesis (Hold E)", "Lifts aimed entity in front of camera; release E to throw.", &ex.telekinesis);
    addToggle(sbx, "Force Field", "Continuously pushes entities away from you.", &st.forceField);
    addFloat(sbx, "Force Field Radius", "Aura radius in meters.", &st.forceFieldRadius, 3.0f, 25.0f, 1.0f, "%.0f m");
    addToggle(sbx, "Gravity Inverter", "Floats nearby peds and vehicles skyward.", &st.gravityInverter);
    addToggle(sbx, "Low-Gravity Cars", "Turns off gravity for nearby vehicles.", &st.lowGravCars);
    addToggle(sbx, "Super Punch", "Melees launch peds and vehicles across the street.", &ex.superPunch);
    addToggle(sbx, "Ground Slam (Air + Ctrl)", "Slams downward on foot and blasts everything nearby.", &ex.groundSlam);
    addToggle(sbx, "Ignition Touch", "Peds that get close to you catch fire.", &ex.ignitionTouch);
    addToggle(sbx, "Chain Explosions", "Wrecked nearby vehicles detonate neighboring cars.", &ex.chainExplosions);
    addToggle(sbx, "Zombie Mode", "Disarms nearby peds and turns them aggressively on you.", &ex.zombieMode);
    addDivider(sbx, "GUN TOYS & CHAOS");
    addToggle(sbx, "Vehicle Gun", "Each shot launches a random vehicle from camera.", &ex.vehicleGun);
    addAction(sbx, "Launch Random Vehicle Now", "Fires one random vehicle ahead.", [this]() { extras_.launchVehicleNow(); }, "FIRE");
    addToggle(sbx, "Freeze Gun", "Entities you shoot freeze in place.", &ex.freezeGun);
    addToggle(sbx, "Gravity Gun", "Entities you shoot lose gravity and float up.", &ex.gravityGun);
    addToggle(sbx, "Ragdoll Gun", "Peds you shoot instantly ragdoll.", &ex.ragdollGun);
    addToggle(sbx, "Car Rain", "Drops cars from the sky around you.", &st.carRain);
    addToggle(sbx, "Ped Rain", "Drops peds from the sky around you.", &st.pedRain);
    addToggle(sbx, "Meteor Shower", "Explosions fall around you outside safe distance.", &st.meteorShower);
    addToggle(sbx, "Fire Trail", "Leaves a burning trail behind you as you move.", &st.fireTrail);
    addToggle(sbx, "Earthquake", "Shakes and hops nearby cars and peds.", &st.earthquake);
    addDivider(sbx, "ONE-SHOT TOYS");
    addAction(sbx, "Ejector Seat", "Ejects you straight up out of your vehicle.", [this]() { features_.triggerEjectorSeat(); });
    addAction(sbx, "Dash Forward", "Quick forward impulse toward camera direction.", [this]() { features_.triggerDash(); });
    addAction(sbx, "Delete Sandbox Spawns", "Cleans up vehicles launched by Vehicle Gun.", [this]() { extras_.deleteAllSandboxSpawns(); });
    ui_.registerPage(std::move(sbx));

    // Creator & Camera subpage
    MenuPage fc;
    fc.id = "freecam";
    fc.title = "Creator & Camera";
    addToggle(fc, "Freecam", "Script camera (WASD + Space/Ctrl + Pad sticks) with noclip fallback.", &st.freecam,
              [this](bool on) { features_.setFreecam(on); });
    addFloat(fc, "Freecam Speed", "Camera fly speed multiplier.", &st.freecamSpeed, 0.25f, 6.0f, 0.25f, "%.2fx");
    addToggle(fc, "First Person Camera", "Head-mounted camera following look direction.", &ex.firstPerson,
              [this](bool on) { extras_.setFirstPerson(on); });
    addFloat(fc, "First Person FOV", "Field of view for First Person camera.", &ex.firstPersonFov, 45.0f, 115.0f, 2.0f, "%.0f deg");
    addToggle(fc, "Ghost Observer", "Free detached spectator camera (Arrows + WASD).", &ex.ghostObserver,
              [this](bool on) { extras_.setGhostObserver(on); });
    addToggle(fc, "Clean Recording Mode", "Hides HUD pill, ESP, and toasts while menu is closed.", &st.cleanMode,
              [this](bool on) { ui_.setCleanMode(on); });
    ui_.registerPage(std::move(fc));

    // Main World page
    MenuPage p;
    p.id = "world";
    p.title = "World & Weather";

    addSub(p, "Weather System (168)", "All GTA VI weather types, Fix Game Weather, rain, wind, snow.", "world_weather", "168");
    addInt(p, "Clock Hour", "0-23.", &st.clockHour, 0, 23, 1,
           [this](int h) { features_.applyClock(h, features_.state().clockMinute); });
    addInt(p, "Clock Minute", "0-55.", &st.clockMinute, 0, 55, 5,
           [this](int m) { features_.applyClock(features_.state().clockHour, m); });
    addToggle(p, "Freeze Clock", "Stops story clock progression.", &st.freezeClock,
              [](bool on) { CLOCK::PAUSE_CLOCK(on ? TRUE : FALSE, FALSE); });
    addAction(p, "Morning (07:00)", "Quick clock preset.", [this]() { features_.applyClock(7, 0); });
    addAction(p, "Noon (12:00)", "Quick clock preset.", [this]() { features_.applyClock(12, 0); });
    addAction(p, "Sunset (19:00)", "Quick clock preset.", [this]() { features_.applyClock(19, 0); });
    addAction(p, "Midnight (00:00)", "Quick clock preset.", [this]() { features_.applyClock(0, 0); });
    addInt(p, "Calendar Year", "Story calendar year.", &ex.clockYear, 2019, 2030, 1);
    addInt(p, "Calendar Month", "1-12.", &ex.clockMonth, 1, 12, 1);
    addInt(p, "Calendar Day", "1-28.", &ex.clockDay, 1, 28, 1);
    addAction(p, "Apply Story Date", "Calls SET_CLOCK_DATE.", [this]() { extras_.applyClockDate(); });

    addDivider(p, "SIMULATION & POPULATION");
    addFloat(p, "Game Speed (Slow-Mo)", "World time scale from 0.1x to 1.0x.", &st.timeScale, 0.1f, 1.0f, 0.05f, "%.2fx",
             [this](float v) { features_.applyTimeScale(v); });
    addChoice(p, "World Gravity", "Sets MISC::SET_GRAVITY_LEVEL.", &st.gravityIndex,
              Features::gravityNames(), [this](int i) { features_.applyGravity(i); });
    addChoice(p, "Traffic Density", "Ambient vehicles (None also stops trains/boats & sweeps).",
              &st.trafficDensityIdx, Features::densityNames());
    addChoice(p, "Pedestrian Density", "Ambient pedestrian density.", &st.pedDensityIdx, Features::densityNames());
    addToggle(p, "Freeze Traffic & Peds", "Freezes nearby ambient entities within 80 m.", &st.freezeWorld);
    addToggle(p, "Riot Mode", "Makes nearby NPCs fight each other.", &st.riotMode);
    addToggle(p, "Riot Includes You", "Allows rioters to target the player too.", &st.riotIncludesPlayer);
    addToggle(p, "Peds Flee From You", "Every ambient ped flees.", &st.pedsFlee);
    addToggle(p, "No Random Police", "Prevents random ambient patrol spawns.", &st.noRandomCops);
    addSub(p, "No Restricted Areas (1.0.2.1)", "Use weapons, attack anyone, steal cars near story houses.", "restricted_areas",
           worldHooks_.restrictedStatus());

    addDivider(p, "CLEAR AREA & MAP");
    addAction(p, "Clear Area Now", "Removes nearby peds/vehicles (sparing yours & missions).",
              [this]() { features_.clearAreaNow(); });
    addChoice(p, "Clear Radius", "Radius for Clear Area and Keep Clear.", &st.clearRadiusIdx, Features::clearRadiusNames());
    addChoice(p, "Clear What", "Everything, Peds, or Vehicles.", &st.clearWhatIdx, Features::clearWhatNames());
    addToggle(p, "Keep Area Clear", "Repeats Clear Area every 1.5 s.", &st.keepAreaClear);
    addToggle(p, "Spare Story Missions", "Skips population type 7 mission entities.", &st.spareMissions);
    addAction(p, "Reveal Whole Map", "Clears pause-map fog (press twice; saved in savegame).",
              [this]() { features_.revealFullMap(); }, "2X");
    addChoice(p, "Timecycle Filter", "Applies ViceHook timecycle mood modifier.", &st.timecycleIndex,
              Features::timecycleNames(), [this](int i) { features_.applyTimecycle(i); });
    addAction(p, "Force Mission Fail", "Wastes player to trigger retry/skip (press twice).",
              [this]() { features_.forceMissionFail(); }, "2X");

    addDivider(p, "LIVE POOLS");
    addInfo(p, "Peds", "Active peds (worldGetAll).", [this]() { return std::to_string(features_.worldCount(VH_WORLD_PEDS)); });
    addInfo(p, "Vehicles", "Active vehicles (worldGetAll).", [this]() { return std::to_string(features_.worldCount(VH_WORLD_VEHICLES)); });
    addInfo(p, "Objects", "Active objects (worldGetAll).", [this]() { return std::to_string(features_.worldCount(VH_WORLD_OBJECTS)); });

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildVisualsPage() {
    auto& vs = visuals_.state();
    MenuPage p;
    p.id = "visuals";
    p.title = "Visuals & ESP";

    addDivider(p, "PED ESP");
    addToggle(p, "Ped ESP", "Draws boxes, health, distance, tracers for nearby peds.", &vs.pedEsp);
    addChoice(p, "Ped Box Style", "Off, Full Box, or Corner Brackets.", &vs.pedBoxStyle, Visuals::boxNames());
    addToggle(p, "Hostile Only", "Show only peds currently in combat with you.", &vs.pedHostileOnly);
    addToggle(p, "Show Dead Peds", "Include dead/downed peds.", &vs.pedShowDead);
    addToggle(p, "Ped Health Bar", "Side health bar on Ped ESP.", &vs.pedHealthBar);
    addToggle(p, "Ped Distance", "Meters label below box.", &vs.pedDistance);
    addToggle(p, "Ped Tracers", "Lines from bottom-center to peds.", &vs.pedTracers);
    addToggle(p, "Off-screen Arrows", "Direction arrows for peds off camera.", &vs.pedArrows);
    addInt(p, "Ped Max Distance", "Meters (20-300).", &vs.pedMaxDist, 20, 300, 10);
    addInt(p, "Ped Max Count", "Max peds drawn simultaneously.", &vs.pedMaxCount, 4, 48, 2);

    addDivider(p, "VEHICLE ESP");
    addToggle(p, "Vehicle ESP", "Draws boxes and info for nearby vehicles.", &vs.vehEsp);
    addChoice(p, "Vehicle Box Style", "Off, Full Box, or Corner Brackets.", &vs.vehBoxStyle, Visuals::boxNames());
    addToggle(p, "Vehicle Health Bar", "Engine health bar above box.", &vs.vehHealthBar);
    addToggle(p, "Vehicle Distance", "Meters label below box.", &vs.vehDistance);
    addToggle(p, "Vehicle Tracers", "Lines from bottom-center to vehicles.", &vs.vehTracers);
    addInt(p, "Vehicle Max Distance", "Meters (20-400).", &vs.vehMaxDist, 20, 400, 15);

    addDivider(p, "RADAR, SPEEDOMETER & CROSSHAIR");
    addToggle(p, "2D Rotating Radar", "Overlay radar plotting peds, vehicles, and waypoint.", &vs.radar);
    addToggle(p, "Radar Rotate With Camera", "Off = North-up.", &vs.radarRotate);
    addChoice(p, "Radar Corner", "Screen corner placement.", &vs.radarCorner, Visuals::radarCornerNames());
    addChoice(p, "Radar Range", "Meters from center to edge.", &vs.radarRange, Visuals::radarRangeNames());
    addChoice(p, "Radar Size", "Small, Medium, or Large.", &vs.radarSize, Visuals::radarSizeNames());
    addToggle(p, "Waypoint 3D Marker", "Screen-projected marker over active waypoint.", &vs.waypointMarker);
    addToggle(p, "Custom Crosshair", "Draw custom reticle at center screen.", &vs.crosshair);
    addToggle(p, "Crosshair Only When Aiming", "Hide crosshair unless free-aiming.", &vs.crosshairOnlyAim);
    addChoice(p, "Crosshair Style", "Dot, Cross, Cross+Dot, T-Shape, Square.", &vs.crosshairStyle, Visuals::chStyleNames());
    addChoice(p, "Crosshair Color", "Color palette.", &vs.crosshairColorIdx, Visuals::colorNames());
    addInt(p, "Crosshair Size", "Length/radius.", &vs.crosshairSize, 2, 20, 1);
    addInt(p, "Crosshair Gap", "Center spacing.", &vs.crosshairGap, 0, 12, 1);
    addToggle(p, "Speedometer", "Digital speed readout with peak speed while driving.", &vs.speedo);
    addChoice(p, "Speedometer Units", "MPH, KM/H, or M/S.", &vs.speedoUnits, Visuals::speedoUnitNames());
    addChoice(p, "Speedometer Position", "Bottom Right, Bottom Centre, Top Right.", &vs.speedoPlace, Visuals::speedoPlaceNames());
    addAction(p, "Reset Peak Speed", "Clears speedometer peak record.", [this]() { visuals_.resetPeakSpeed(); });

    addDivider(p, "RECORDING & CAPTURE");
    addToggle(p, "Hide From Capture", "Uses SetWindowDisplayAffinity (OBS Display Capture/screenshots).",
              &cfg_.cfg().hideFromCapture, [this](bool) { ui_.applyCaptureAffinity(); cfg_.save(); });
    addToggle(p, "Show ESP In Clean Mode", "Keep visuals drawn while Clean Recording Mode is on.", &vs.showInClean);
    addInt(p, "Visuals Opacity (%)", "Global overlay alpha.", &vs.opacityPct, 20, 100, 5);

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildNpcPage() {
    auto& wl = worldLife_.state();
    MenuPage p;
    p.id = "npc";
    p.title = "NPC Inspector";

    addInfo(p, "Selected NPC", "Currently targeted ped.", [this]() { return worldLife_.npcStatus(); });
    addAction(p, "Select Aimed Ped", "Picks the ped under your crosshair.", [this]() { worldLife_.npcSelectAimed(); }, "AIM");
    addAction(p, "Next Nearby Ped", "Cycles forward through nearby peds.", [this]() { worldLife_.npcNext(1); });
    addAction(p, "Previous Nearby Ped", "Cycles backward through nearby peds.", [this]() { worldLife_.npcNext(-1); });
    addInt(p, "Scan Radius (m)", "Search radius around player.", &wl.npcRadius, 10, 120, 5);
    addToggle(p, "Show Overhead Marker", "Highlights selected NPC on screen.", &wl.npcMarker);

    addDivider(p, "COMMANDS");
    addAction(p, "Teleport To NPC", "Warps you beside the selected ped.", [this]() { worldLife_.npcTeleportTo(); });
    addAction(p, "Bring NPC To Me", "Warps the selected ped beside you.", [this]() { worldLife_.npcBringToMe(); });
    addAction(p, "Recruit As Bodyguard", "Adds selected NPC to your armed squad.", [this]() { worldLife_.npcRecruitGuard(); }, "GUARD");
    addAction(p, "Play As Selected NPC", "Transfers player control to this ped.", [this]() { worldLife_.npcBecome(); });
    addAction(p, "Give Assault Rifle", "Equips selected NPC with a rifle.", [this]() { worldLife_.npcGiveRifle(); });
    addAction(p, "Disarm NPC", "Removes all weapons from selected NPC.", [this]() { worldLife_.npcDisarm(); });
    addAction(p, "Freeze NPC", "Locks selected NPC in place.", [this]() { worldLife_.npcFreeze(true); });
    addAction(p, "Unfreeze NPC", "Unfreezes selected NPC.", [this]() { worldLife_.npcFreeze(false); });
    addAction(p, "Revive / Heal NPC", "Restores full health and clears tasks.", [this]() { worldLife_.npcRevive(); });
    addAction(p, "Kill NPC", "Sets health to 0.", [this]() { worldLife_.npcKill(); });
    addAction(p, "Explode Head", "Calls EXPLODE_PED_HEAD.", [this]() { worldLife_.npcExplodeHead(); });
    addAction(p, "Delete NPC", "Removes selected NPC from the world.", [this]() { worldLife_.npcDelete(); });

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildBodyguardsPage() {
    auto& wl = worldLife_.state();
    MenuPage p;
    p.id = "bodyguards";
    p.title = "Bodyguards";

    addInfo(p, "Active Squad", "Max 7 loyal armed bodyguards.", [this]() {
        return std::to_string(worldLife_.guardCount()) + " / 7";
    });
    addAction(p, "Spawn Bodyguard", "Spawns a loyal armed guard beside you.", [this]() {
        worldLife_.spawnBodyguard(0, "Bodyguard");
    }, "HIRE");
    addChoice(p, "Guard Weapon Preset", "Weapon given to newly hired guards.", &wl.bgWeaponPreset, WorldLife::bgWeaponNames());
    addToggle(p, "Invincible Guards", "Protects all guards from damage.", &wl.bgInvincible);
    addFloat(p, "Follow Distance", "Formation spacing behind you.", &wl.bgFollowDist, 1.5f, 10.0f, 0.5f, "%.1f m");
    addDivider(p, "SQUAD ORDERS");
    addAction(p, "Attack Aimed Target", "Orders squad to engage ped under crosshair.", [this]() { worldLife_.attackAimedWithGuards(); });
    addAction(p, "Attack Nearest Hostile", "Orders squad to engage active attacker.", [this]() { worldLife_.attackHostilesWithGuards(); });
    addAction(p, "Regroup / Teleport Here", "Brings all guards back to you.", [this]() { worldLife_.teleportGuardsToMe(); });
    addAction(p, "Heal All Guards", "Restores full health on entire squad.", [this]() { worldLife_.healGuards(); });
    addAction(p, "Reset To Follow", "Cancels combat tasks and resumes formation.", [this]() { worldLife_.clearGuardsTasks(); });
    addAction(p, "Dismiss & Delete All", "Removes all spawned bodyguards.", [this]() { worldLife_.deleteAllGuards(); }, "CLEAR");

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildAnimationsPages() {
    auto& wl = worldLife_.state();
    MenuPage root;
    root.id = "animations";
    root.title = "Animations (1,424)";

    addAction(root, "Stop Animation", "Ends current scenario on target.", [this]() { worldLife_.stopAnimation(); });
    addAction(root, "Search Animations...", "Filter all 1,424 scenario animations by keyword.", [this]() {
        ui_.openTextPrompt("Search animations (e.g. dance, sit, smoke):", animQuery_, [this](const std::string& q) {
            animQuery_ = q;
            ui_.openPage("anim_search");
        }, 32);
    }, "FIND");
    addChoice(root, "Play On", "Who performs the animation.", &wl.animTarget, {"You", "Nearest Ped", "Everyone Nearby"});
    addChoice(root, "Method", "In Place or anchored At Position.", &wl.animMethod, {"In Place", "At Position"});
    addToggle(root, "Play Intro Transition", "Enters scenario smoothly when supported.", &wl.animIntro);
    addAction(root, "Replay Last", "Replays the last selected scenario.", [this]() { worldLife_.replayLastAnimation(); });
    addAction(root, "Random Animation", "Plays a random scenario.", [this]() { worldLife_.playRandomAnimation(); });
    addDivider(root, "GROUPS (19)");

    for (const auto& g : WorldLife::animGroups()) {
        std::string pid = "anim_grp_" + std::to_string(g.idx);
        MenuPage sub;
        sub.id = pid;
        sub.title = g.name;
        for (const auto& it : WorldLife::animsInGroup(g.idx)) {
            uint32_t h = it.hash; std::string nm = it.name;
            char hb[16]; std::snprintf(hb, sizeof(hb), "0x%08X", h);
            addAction(sub, nm, std::string("Scenario ") + hb + ".", [this, h, nm]() {
                worldLife_.playAnimation(h, nm);
            });
        }
        ui_.registerPage(std::move(sub));
        addSub(root, g.name, "Browse " + std::string(g.name) + " scenarios.", pid, std::to_string(g.count));
    }
    ui_.registerPage(std::move(root));

    MenuPage sr;
    sr.id = "anim_search";
    sr.title = "Animation Search";
    sr.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        auto hits = WorldLife::searchAnims(animQuery_, 100);
        if (hits.empty()) { addInfo(pg, "No animations match", animQuery_, []() { return "0"; }); return; }
        for (const auto& it : hits) {
            uint32_t h = it.hash; std::string nm = it.name;
            addAction(pg, nm, "Play scenario animation.", [this, h, nm]() { worldLife_.playAnimation(h, nm); });
        }
    };
    ui_.registerPage(std::move(sr));
}

void MenuBuilder::buildItemsPages() {
    auto& wl = worldLife_.state();
    MenuPage root;
    root.id = "items";
    root.title = "Item Spawner (1,627)";

    addAction(root, "Search Items...", "Find cards, relics, tools, food, or story items.", [this]() {
        ui_.openTextPrompt("Search items (e.g. staks, gold, watch):", itemQuery_, [this](const std::string& q) {
            itemQuery_ = q;
            ui_.openPage("item_search");
        }, 32);
    }, "FIND");
    addInt(root, "Give Amount", "Quantity per request.", &wl.itemGiveAmount, 1, 99, 1);
    addToggle(root, "Mark Found In Collection", "Registers item in collectable tracker when supported.", &wl.itemMarkFound);
    addDivider(root, "CATEGORIES (15)");

    auto cats = WorldLife::itemCategories();
    for (size_t c = 0; c < cats.size(); ++c) {
        auto list = WorldLife::itemsInCategory(int(c));
        std::string pid = "item_cat_" + std::to_string(c);
        MenuPage sub;
        sub.id = pid;
        sub.title = cats[c];
        for (const auto& it : list) {
            uint32_t h = it.hash; std::string nm = it.name;
            addAction(sub, nm, it.desc ? it.desc : "", [this, h, nm]() {
                worldLife_.giveCatalogItem(h, nm);
            }, "GIVE");
        }
        ui_.registerPage(std::move(sub));
        addSub(root, cats[c], "Browse " + cats[c] + ".", pid, std::to_string(list.size()));
    }
    ui_.registerPage(std::move(root));

    MenuPage sr;
    sr.id = "item_search";
    sr.title = "Item Search";
    sr.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        auto hits = WorldLife::searchItems(itemQuery_, 100);
        if (hits.empty()) { addInfo(pg, "No items match", itemQuery_, []() { return "0"; }); return; }
        for (const auto& it : hits) {
            uint32_t h = it.hash; std::string nm = it.name;
            addAction(pg, nm, it.desc ? it.desc : "", [this, h, nm]() { worldLife_.giveCatalogItem(h, nm); }, "GIVE");
        }
    };
    ui_.registerPage(std::move(sr));
}

void MenuBuilder::buildHashSpawnerPage() {
    MenuPage p;
    p.id = "hash_spawner";
    p.title = "Spawn by Hash / Name";
    p.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        auto& wl = worldLife_.state();
        addAction(pg, "Enter Hash / Key / Name...", "Supports 0xHASH, 16-digit key, decimal, or model name.", [this]() {
            worldLife_.promptAndSpawnHash();
        }, "TYPE");
        addChoice(pg, "Force Type", "Auto detects 32-bit hash vs 64-bit model key.", &wl.hashForceKind, WorldLife::hashKindNames());
        addDivider(pg, "RECENT (20 MAX)");
        const auto& rec = worldLife_.hashRecent();
        if (rec.empty()) {
            addInfo(pg, "No recent entries", "History saves to spawn_by_hash.ini.", []() { return "0"; });
        }
        for (size_t i = 0; i < rec.size(); ++i) {
            char hb[24];
            std::snprintf(hb, sizeof(hb), "0x%llX", static_cast<unsigned long long>(rec[i].value));
            addAction(pg, rec[i].label, std::string("Re-run ") + hb, [this, i]() {
                worldLife_.rerunHashRecent(i);
            }, hb);
        }
    };
    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildSpoonerPage() {
    auto& wl = worldLife_.state();
    MenuPage p;
    p.id = "spooner";
    p.title = "Spooner Mode";

    addToggle(p, "Spooner Free-Cam", "WASD + Space/Ctrl fly, Arrows look, Q/E rotate, Z/X distance.",
              &wl.spoonerActive, [this](bool on) { worldLife_.setSpooner(on); });
    addInfo(p, "Selected Entity", "Currently grabbed or spawned entity.", [this]() { return worldLife_.spoonerSelectedText(); });
    addInfo(p, "Placed Entities", "Count created this session.", [this]() { return std::to_string(worldLife_.spoonerPlacedCount()); });
    addFloat(p, "Camera Speed", "Fly speed multiplier.", &wl.spoonerSpeed, 0.25f, 6.0f, 0.25f, "%.2fx");
    addFloat(p, "Hold Distance", "Distance ahead of camera while dragging.", &wl.spoonerDist, 2.0f, 60.0f, 1.0f, "%.0f m");
    addToggle(p, "Freeze New Spawns", "Locks newly placed objects/peds/vehicles in place.", &wl.spoonerFreezeNew);

    addDivider(p, "SELECTION ACTIONS");
    addAction(p, "Select & Grab Aimed Entity", "Raycasts from camera and attaches entity.", [this]() { worldLife_.spoonerSelectAimed(); }, "GRAB");
    addAction(p, "Spawn Quick Object (Random)", "Places a prop ahead from objects catalog.", [this]() {
        if (!catalog_.objects().empty()) {
            const auto& e = catalog_.objects()[size_t(rand() % int(catalog_.objects().size()))];
            worldLife_.spoonerSpawnObject(e.key, e.display);
        }
    });
    addAction(p, "Spawn Random Vehicle", "Places a vehicle ahead in Spooner.", [this]() {
        if (!catalog_.vehicles().empty()) {
            const auto& e = catalog_.vehicles()[size_t(rand() % int(catalog_.vehicles().size()))];
            worldLife_.spoonerSpawnVehicle(e.key, e.display);
        }
    });
    addAction(p, "Drop To Ground", "Snaps selected entity onto ground Z.", [this]() { worldLife_.spoonerDropToGround(); });
    addAction(p, "Clone Selected", "Duplicates selected vehicle, ped, or object.", [this]() { worldLife_.spoonerCloneSelected(); });
    addAction(p, "Toggle Freeze Selected", "Freezes or unfreezes selected entity.", [this]() { worldLife_.spoonerToggleFreeze(); });
    addAction(p, "Toggle Invincible Selected", "Toggles god mode on selected entity.", [this]() { worldLife_.spoonerToggleInvincible(); });
    addAction(p, "Delete Selected", "Removes selected entity.", [this]() { worldLife_.spoonerDeleteSelected(); });
    addAction(p, "Delete All Placed", "Cleans up every Spooner entity from this session.", [this]() { worldLife_.spoonerDeleteAllPlaced(); }, "CLEAR");

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildPedSpawnerPages() {
    MenuPage root;
    root.id = "peds";
    root.title = "Spawners & Items";
    addSub(root, "Spawn by Hash / Name", "Spawn any model key, weapon, part, or item hash.", "hash_spawner", "", "HASH");
    addSub(root, "Item Spawner (1,627)", "STAKS cards, relics, tools, food, story items.", "items", "1627");
    addSub(root, "Bodyguards Squad", "Hire up to 7 armed loyal bodyguards.", "bodyguards",
           std::to_string(worldLife_.guardCount()));
    addSub(root, "Object / Prop Spawner", "Spawn world props ahead of player.", "objects",
           std::to_string(catalog_.objects().size()));
    addDivider(root, "PED CATEGORIES");
    for (const auto& cat : catalog_.categoriesOf(catalog_.peds())) {
        std::string pid = "ped_cat_" + cat;
        int cnt = 0;
        MenuPage sub;
        sub.id = pid;
        sub.title = "Peds: " + cat;
        for (const auto& e : catalog_.peds()) {
            if (e.category != cat) continue;
            ++cnt;
            uint64_t k = e.key; std::string lbl = e.display;
            addAction(sub, e.display, "Spawn " + e.name + " ahead of player.",
                      [this, k, lbl]() { features_.spawnPedByKey(k, lbl); }, e.name);
        }
        ui_.registerPage(std::move(sub));
        addSub(root, cat, "Spawn peds in " + cat + ".", pid, std::to_string(cnt));
    }
    ui_.registerPage(std::move(root));
}

void MenuBuilder::buildObjectSpawnerPages() {
    MenuPage root;
    root.id = "objects";
    root.title = "Object Spawner";
    for (const auto& cat : catalog_.categoriesOf(catalog_.objects())) {
        std::string pid = "obj_cat_" + cat;
        int cnt = 0;
        MenuPage sub;
        sub.id = pid;
        sub.title = "Objects: " + cat;
        for (const auto& e : catalog_.objects()) {
            if (e.category != cat) continue;
            ++cnt;
            uint64_t k = e.key; std::string lbl = e.display;
            addAction(sub, e.display, "Spawn " + e.name + " ahead of player.",
                      [this, k, lbl]() { features_.spawnObjectByKey(k, lbl); }, e.name);
        }
        ui_.registerPage(std::move(sub));
        addSub(root, cat, "Spawn props in " + cat + ".", pid, std::to_string(cnt));
    }
    ui_.registerPage(std::move(root));
}

void MenuBuilder::buildSearchPage() {
    MenuPage p;
    p.id = "search";
    p.title = "Search All";
    p.onOpen = [this](MenuPage&) { rebuildSearchResults(ui_.searchQuery()); };
    ui_.registerPage(std::move(p));
    rebuildSearchResults("");
}

void MenuBuilder::rebuildSearchResults(const std::string& query) {
    MenuPage* p = ui_.findPage("search");
    if (!p) return;
    p->items.clear();

    MenuItem box;
    box.kind = ItemKind::Search;
    box.label = "Search";
    box.description = "Type to filter menu options, vehicles, weapons, peds, objects, landmarks, items, and anims.";
    p->items.push_back(std::move(box));

    std::string q = toLower(query);
    if (q.empty()) {
        addInfo(*p, "Start typing to search", "Searches menu rows and all loaded catalogs.", []() { return "READY"; });
        return;
    }

    int added = 0;
    constexpr int kMaxResults = 80;

    // 1. Search top-level menu rows & actions
    for (const auto& kv : ui_.pages()) {
        if (kv.first == "search" || kv.first == "favorites" ||
            kv.first.rfind("veh_cat_", 0) == 0 || kv.first.rfind("ped_cat_", 0) == 0 ||
            kv.first.rfind("obj_cat_", 0) == 0 || kv.first.rfind("mdl_cat_", 0) == 0 ||
            kv.first.rfind("tp_reg_", 0) == 0 || kv.first.rfind("wpn_cat_", 0) == 0 ||
            kv.first.rfind("wgrp_", 0) == 0 || kv.first.rfind("anim_grp_", 0) == 0 ||
            kv.first.rfind("item_cat_", 0) == 0 || kv.first.rfind("wardrobe_cat_", 0) == 0) continue;
        for (const auto& src : kv.second.items) {
            if (added >= 22) break;
            if (src.kind == ItemKind::Divider || src.kind == ItemKind::Search) continue;
            if (containsCI(src.label, q) || containsCI(src.description, q)) {
                MenuItem copy = src;
                copy.badge = {"MENU", cfg_.theme().accent};
                p->items.push_back(std::move(copy));
                ++added;
            }
        }
    }

    // 2. Catalogs
    for (const auto& v : catalog_.vehicles()) {
        if (added >= kMaxResults) break;
        if (containsCI(v.display, q) || containsCI(v.name, q)) {
            uint64_t k = v.key; std::string lbl = v.display;
            addAction(*p, v.display, "Spawn vehicle: " + v.name, [this, k, lbl]() { features_.spawnVehicleByKey(k, lbl); }, v.category);
            p->items.back().badge = {"VEH", cfg_.theme().accent2};
            p->items.back().preview = {PreviewKind::Vehicle, v.name, v.display, v.category, "", "Game studio preview via ViceHook.", v.key};
            ++added;
        }
    }
    for (const auto& w : catalog_.weapons()) {
        if (added >= kMaxResults) break;
        if (containsCI(w.name, q) || containsCI(w.category, q)) {
            uint32_t h = w.hash; std::string lbl = w.name;
            addAction(*p, w.name, w.desc, [this, h, lbl]() { features_.giveWeaponByHash(h, lbl); }, w.category);
            p->items.back().badge = {"WPN", cfg_.theme().warn};
            p->items.back().preview = {PreviewKind::Weapon, "", w.name, w.category, w.meta, w.desc, w.hash};
            ++added;
        }
    }
    for (const auto& l : catalog_.locations()) {
        if (added >= kMaxResults) break;
        if (containsCI(l.name, q) || containsCI(l.region, q)) {
            float x = l.x, y = l.y, z = l.z; std::string lbl = l.name;
            addAction(*p, l.name, "Teleport to " + l.name, [this, x, y, z, lbl]() { features_.teleportSafe(x, y, z, lbl, true); }, l.region);
            p->items.back().badge = {"TP", cfg_.theme().ok};
            ++added;
        }
    }
    for (const auto& it : WorldLife::searchItems(q, 10)) {
        if (added >= kMaxResults) break;
        uint32_t h = it.hash; std::string lbl = it.name;
        addAction(*p, lbl, it.desc ? it.desc : "Story item", [this, h, lbl]() { worldLife_.giveCatalogItem(h, lbl); }, "ITEM");
        p->items.back().badge = {"ITM", cfg_.theme().accent};
        ++added;
    }
    for (const auto& a : WorldLife::searchAnims(q, 10)) {
        if (added >= kMaxResults) break;
        uint32_t h = a.hash; std::string lbl = a.name;
        addAction(*p, lbl, "Play scenario animation", [this, h, lbl]() { worldLife_.playAnimation(h, lbl); }, "ANIM");
        p->items.back().badge = {"ANM", cfg_.theme().accent2};
        ++added;
    }
    for (const auto& e : catalog_.peds()) {
        if (added >= kMaxResults) break;
        if (containsCI(e.display, q) || containsCI(e.name, q)) {
            uint64_t k = e.key; std::string lbl = e.display;
            addAction(*p, e.display, "Spawn ped: " + e.name, [this, k, lbl]() { features_.spawnPedByKey(k, lbl); }, e.category);
            p->items.back().badge = {"PED", cfg_.theme().accent};
            ++added;
        }
    }
    for (const auto& e : catalog_.objects()) {
        if (added >= kMaxResults) break;
        if (containsCI(e.display, q) || containsCI(e.name, q)) {
            uint64_t k = e.key; std::string lbl = e.display;
            addAction(*p, e.display, "Spawn object: " + e.name, [this, k, lbl]() { features_.spawnObjectByKey(k, lbl); }, e.category);
            p->items.back().badge = {"OBJ", 0xC4C9E2FF};
            ++added;
        }
    }
    if (added == 0) addInfo(*p, "No matches for \"" + query + "\"", "", []() { return "0"; });
}

void MenuBuilder::buildThemePage() {
    MenuPage p;
    p.id = "themes";
    p.title = "Theme Studio";
    p.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        addInfo(pg, "Active Theme", "Drop .ini files into mods\\Vicefart\\themes\\.", [this]() { return cfg_.theme().name; });
        addToggle(pg, "Synthwave Sun Graphic", "Draws the split-horizon sun inside the banner.", &cfg_.cfg().accentSunGraphic);
        addDivider(pg, "PALETTES");
        for (size_t i = 0; i < cfg_.themes().size(); ++i) {
            const auto& th = cfg_.themes()[i];
            int idx = int(i); std::string nm = th.name;
            addAction(pg, th.name, th.isCustom ? "Custom .ini theme." : "Built-in palette.", [this, idx, nm]() {
                cfg_.selectThemeIndex(idx);
                cfg_.save();
                ui_.pushToast("Theme Applied", nm, ToastKind::Success);
                ui_.requestPageRebuild("themes");
            }, (int(i) == cfg_.currentThemeIndex()) ? "ACTIVE" : (th.isCustom ? "CUSTOM" : "BUILT-IN"));
            pg.items.back().badge = {"", th.accent};
        }
        addDivider(pg, "CUSTOM FILES");
        addAction(pg, "Reload Themes Folder", "Rescans mods\\Vicefart\\themes\\*.ini.", [this]() {
            cfg_.loadThemes();
            ui_.pushToast("Themes Reloaded", std::to_string(cfg_.themes().size()) + " ready.", ToastKind::Info);
            ui_.requestPageRebuild("themes");
        });
    };
    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildSettingsPage() {
    MenuPage p;
    p.id = "settings";
    p.title = "Settings";
    auto& c = cfg_.cfg();

    addAction(p, "Turn Everything Off", "Disables all active cheats, visual overlays, cameras, and toys.",
              [this]() { turnEverythingOff(); }, "RESET");
    addChoice(p, "Layout Mode", "Wide = 2-column dashboard with embedded preview; Compact = narrow list with side preview.",
              &c.layoutMode, {"Wide Dashboard", "Compact List"}, [this](int) {
        cfg_.save();
        if (cfg_.cfg().layoutMode == 0) ui_.switchSection("settings");
        ui_.pushToast("Layout Updated", cfg_.cfg().layoutMode == 0 ? "Wide Dashboard" : "Compact List", ToastKind::Info, 2.0f);
    });
    addToggle(p, "Live Preview Cards", "Shows studio vehicle images & weapon specs when highlighted.", &c.showPreviews,
              [this](bool) { cfg_.save(); });
    addAction(p, "Show Welcome Screen", "Re-opens the first-run welcome / layout picker screen.",
              [this]() { ui_.showWelcome(true); }, "OPEN");
    addChoice(p, "Open / Close Key", "Saved by name in Vicefart.ini (you can also edit open_key= to any key like F4, X, PgUp).",
              &openKeyChoiceIdx_, kOpenKeyLabels, [this](int idx) {
        cfg_.cfg().openKey = kOpenKeys[std::clamp(idx, 0, 6)];
        if (getHookKey(VH_KEY_RELOAD) == cfg_.cfg().openKey) {
            setHookKey(VH_KEY_RELOAD, VK_PAUSE);
            ui_.pushToast("Reload Key Moved", "ViceHook reload moved to Pause.", ToastKind::Warning);
        }
        cfg_.save();
        ui_.pushToast("Hotkey Updated", "Menu key: " + ConfigManager::keyName(cfg_.cfg().openKey), ToastKind::Info);
    });
    addChoice(p, "Dock Preset", "Drag the header to move freely, or drag bottom-right corner to resize.", &posPresetIdx_,
              {"Top-Left", "Top-Right", "Center"}, [this](int idx) {
        if (idx == 0) { cfg_.cfg().posX = 0.022f; cfg_.cfg().posY = 0.042f; }
        else if (idx == 1) { cfg_.cfg().posX = std::max(0.02f, 1.0f - (cfg_.cfg().layoutMode == 0 ? cfg_.cfg().wideWidth : cfg_.cfg().width) * cfg_.cfg().scale - 0.022f); cfg_.cfg().posY = 0.042f; }
        else { cfg_.cfg().posX = 0.28f; cfg_.cfg().posY = 0.20f; }
        cfg_.save();
    });
    addFloat(p, "Position X", "Horizontal position.", &c.posX, 0.0f, 0.85f, 0.01f, "%.2f");
    addFloat(p, "Position Y", "Vertical position.", &c.posY, 0.0f, 0.80f, 0.01f, "%.2f");
    addFloat(p, "Wide Width", "Floating dashboard width in Wide mode.", &c.wideWidth, 0.36f, 0.72f, 0.01f, "%.2f");
    addFloat(p, "Compact Width", "Card width in Compact mode.", &c.width, 0.17f, 0.36f, 0.005f, "%.3f");
    addFloat(p, "UI Scale", "Global UI scale.", &c.scale, 0.75f, 1.35f, 0.05f, "%.2fx");
    addFloat(p, "Corner Radius", "Rounding of panels, cards, and pills.", &c.cornerRadius, 0.0f, 22.0f, 1.0f, "%.0fpx");
    addFloat(p, "Glass Opacity", "Main backdrop transparency.", &c.glassOpacity, 0.45f, 1.00f, 0.02f, "%.2f");
    addInt(p, "Visible Rows", "Rows before scrolling.", &c.visibleRows, 6, 16, 1);

    addDivider(p, "NAVIGATION & INPUT");
    addToggle(p, "Arrow Keys Navigation", "Use Up/Down/Left/Right arrows to navigate.", &c.navArrows, [this](bool) { cfg_.save(); });
    addToggle(p, "WASD Navigation", "Use W/A/S/D keys to navigate (turn off to use Arrows/Numpad only).", &c.navWasd, [this](bool) { cfg_.save(); });
    addToggle(p, "Numpad Navigation", "Use Numpad 8/2/4/6/5/0 keys to navigate.", &c.navNumpad, [this](bool) { cfg_.save(); });
    addToggle(p, "Q / E Section Switch", "Cycle Wide sidebar sections with Q and E.", &c.navQeSections, [this](bool) { cfg_.save(); });
    addToggle(p, "Mouse Support", "Hover, click, wheel, drag sliders, header & corner resize.", &c.mouseEnabled, [this](bool) { cfg_.save(); });
    addToggle(p, "Draw Mouse Cursor", "Shows a custom pointer cursor while menu is open (fixes hidden game cursor).", &c.showCursor, [this](bool) { cfg_.save(); });
    addToggle(p, "Lock Camera While Open", "Uses VH_BLOCK_MOUSE_POINTER so moving the mouse doesn't spin the camera.", &c.blockMouseCamera, [this](bool) { cfg_.save(); });
    addToggle(p, "Gamepad Support", "D-Pad + LB+Right toggle.", &c.useGamepad, [this](bool) { cfg_.save(); });

    addDivider(p, "VISUAL & HUD WATERMARKS");
    addToggle(p, "Smooth Animations", "Fade, glide selection, pill toggles, sliders, page & preview transitions.", &c.animations, [this](bool) { cfg_.save(); });
    addToggle(p, "Row Stripes", "Alternating subtle shading.", &c.showStripes);
    addToggle(p, "Outer Glow & Border", "Subtle glass frame edge.", &c.showBorder);
    addToggle(p, "Breadcrumb Bar", "Navigation trail under title (Compact mode).", &c.showBreadcrumb);
    addToggle(p, "Description Box", "Contextual help panel.", &c.showDescription);
    addToggle(p, "Key-Hint Footer", "Keyboard / Xbox / PlayStation hints.", &c.showFooter);
    addToggle(p, "Hide From Capture", "Hides Vicefart overlay from OBS Display Capture/screenshots.",
              &c.hideFromCapture, [this](bool) { ui_.applyCaptureAffinity(); cfg_.save(); });
    addToggle(p, "FPS Watermark (Top-Right)", "Master toggle for top-right watermark pill.", &c.showHudPill, [this](bool) { cfg_.save(); });
    addToggle(p, "HUD: Show FPS", "FPS counter inside watermark.", &c.showHudFps, [this](bool) { cfg_.save(); });
    addToggle(p, "HUD: Show Frame Time (ms)", "Frame latency readout inside watermark.", &c.showHudLatency, [this](bool) { cfg_.save(); });
    addToggle(p, "HUD: Show Wallet Cash", "Wallet balance inside watermark.", &c.showHudCash, [this](bool) { cfg_.save(); });
    addToggle(p, "HUD: Coordinates Pill (BR)", "Floating XYZ readout in bottom-right corner.", &c.showHudCoords, [this](bool) { cfg_.save(); });

    addDivider(p, "CONFIG");
    addAction(p, "Save Config Now", "Writes mods\\Vicefart\\Vicefart.ini.", [this]() {
        cfg_.save();
        ui_.pushToast("Config Saved", "Vicefart.ini updated.", ToastKind::Success);
    });
    addAction(p, "Reset UI Defaults", "Restores default layout, scale, hotkey, and theme.", [this]() {
        cfg_.resetDefaults();
        openKeyChoiceIdx_ = 0;
        posPresetIdx_ = 0;
        cfg_.save();
        ui_.pushToast("Defaults Restored", "UI configuration reset.", ToastKind::Warning);
    });

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildStoryAndWalletPages() {
    auto& ss = storyStats_.state();
    MenuPage p;
    p.id = "story_stats";
    p.title = "Jason & Lucia / Economy";

    addDivider(p, "EXACT WALLET & BUCKME (1.0.2.1)");
    addInfo(p, "Engine Status", "Signature-checked 1.0.2.1 inventory & transactions.", [this]() { return storyStats_.walletStatusText(); });
    addInfo(p, "Exact Wallet Cash", "Game getter (0x00B7C9E0).", [this]() {
        int64_t c = -1; storyStats_.readBalances(&c, nullptr, nullptr, nullptr); return formatMoney(c);
    });
    addInfo(p, "Exact BuckMe Bank", "Game getter (0x00B7C910).", [this]() {
        int64_t b = -1; storyStats_.readBalances(nullptr, nullptr, &b, nullptr); return formatMoney(b);
    });
    addInfo(p, "Exact Stash", "Game getter (0x00B7C990).", [this]() {
        int64_t s = -1; storyStats_.readBalances(nullptr, &s, nullptr, nullptr); return formatMoney(s);
    });
    addAction(p, "Add $5,000 Wallet (Tx)", "Credits via game transaction (works from $0, max $20,000).", [this]() { storyStats_.walletAddExact(5000); });
    addAction(p, "Set Wallet = $20,000", "Sets exact wallet balance to max $20,000.", [this]() { storyStats_.walletSetExact(20000); });
    addAction(p, "Deposit $100,000 BuckMe (Tx)", "Books real deposit via bank transaction.", [this]() { storyStats_.buckMeDeposit(100000); });
    addAction(p, "Deposit $1,000,000 BuckMe (Tx)", "Books real deposit up to chapter limit.", [this]() { storyStats_.buckMeDeposit(1000000); });
    addAction(p, "Custom BuckMe Deposit...", "Enter any amount to deposit into BuckMe.", [this]() {
        ui_.openTextPrompt("Deposit into BuckMe ($):", "500000", [this](const std::string& t) {
            int64_t amt = std::strtoll(t.c_str(), nullptr, 10);
            if (amt > 0) storyStats_.buckMeDeposit(amt);
        }, 16);
    });
    addToggle(p, "Lock Wallet ($20,000)", "Tops wallet back up automatically if spent.", &ss.lockWallet);
    addToggle(p, "Lock BuckMe ($100,000)", "Deposits back into BuckMe automatically if below target.", &ss.lockBuckMe);

    addDivider(p, "RELATIONSHIP METER (1.0.2.1)");
    addInfo(p, "Current Relationship", "Jason & Lucia bond value.", [this]() { return storyStats_.relationshipText(); });
    addInt(p, "Target Points (0-100)", "Widens story bounds temporarily and sets grade.", &ss.relTarget, 0, 100, 5);
    addAction(p, "Apply Relationship Points", "Sets relationship to target value.", [this]() { storyStats_.applyRelationship(storyStats_.state().relTarget); }, "SET");
    addToggle(p, "Lock Relationship", "Re-applies target if changed.", &ss.relLock);

    addDivider(p, "CRIMINAL PROFILE");
    for (int who = 0; who < 2; ++who) {
        std::string nm = who == 0 ? "Jason" : "Lucia";
        addInfo(p, nm + " Current", "Live temperament / condition.", [this, who]() { return storyStats_.criminalText(who); });
        addChoice(p, nm + " Profile", "Select profile (Professional..Irredeemable).", &ss.crimPick[who],
                  StoryStats::criminalNames(), [this, who](int i) { storyStats_.applyCriminalProfile(who, i); });
        addFloat(p, nm + " Score (-100..+10)", "Direct temperament score.", &ss.crimScore[who], -100.0f, 10.0f, 5.0f, "%.0f",
                 [this, who](float) { storyStats_.applyCriminalScore(who); });
        addToggle(p, "Lock " + nm + " Profile", "Keeps chosen score & condition.", &ss.crimLock[who]);
    }

    addDivider(p, "TRAINING LEVELS (1.0.2.1 VM)");
    addInfo(p, "VM Status", "Story VM ScriptCharacterPhysique scan.", [this]() { return storyStats_.trainingStatus(); });
    addAction(p, "Scan Training Data", "Finds Jason & Lucia physique records on worker fiber.", [this]() { storyStats_.scanTrainingNow(); }, "SCAN");
    for (int who = 0; who < 2; ++who) {
        std::string nm = who == 0 ? "Jason" : "Lucia";
        addInt(p, nm + " Strength", "0-based Fitness level (0..3 / Lucia 4).", &ss.trainStrength[who], 0, who == 1 ? 4 : 3, 1);
        addInt(p, nm + " Cardio", "0..3 stamina level.", &ss.trainCardio[who], 0, 3, 1);
        addInt(p, nm + " Focus", "0..3 focus level.", &ss.trainFocus[who], 0, 3, 1);
        addAction(p, "Apply " + nm + " Training", "Writes physique record + +10 max HP/stamina.", [this, who]() { storyStats_.applyTraining(who); }, "APPLY");
        addToggle(p, "Lock " + nm + " Training", "Re-applies training levels every 2 s.", &ss.trainLock[who]);
    }

    ui_.registerPage(std::move(p));

    // Restricted Areas subpage
    auto& wh = worldHooks_.state();
    MenuPage ra;
    ra.id = "restricted_areas";
    ra.title = "No Restricted Areas";
    addInfo(ra, "Hook Status", "Byte-verified 1.0.2.1 detour status.", [this]() { return worldHooks_.restrictedStatus(); });
    addToggle(ra, "No Restricted Areas", "Master toggle (lifts area checks near story houses/rooms).",
              &wh.restrictedOn, [this](bool) { worldHooks_.applyRestricted(); });
    addToggle(ra, "Use Weapons", "Draw, aim, fire, and throw weapons inside safe zones.",
              &wh.restWeapons, [this](bool) { worldHooks_.applyRestricted(); });
    addToggle(ra, "Attack Anyone", "Allow shooting/fighting protected tenants & targets.",
              &wh.restAttack, [this](bool) { worldHooks_.applyRestricted(); });
    addToggle(ra, "Spare Story Characters", "Keep Jason/Lucia & group protected.",
              &wh.restSpareStory, [this](bool) { worldHooks_.applyRestricted(); });
    addToggle(ra, "Steal Cars", "Allow stealing vehicles near story neighbourhoods.",
              &wh.restStealCars, [this](bool) { worldHooks_.applyRestricted(); });
    ui_.registerPage(std::move(ra));
}

void MenuBuilder::buildWardrobeAndBodyPages() {
    MenuPage root;
    root.id = "wardrobe";
    root.title = "Wardrobe & Body Shape";

    addInfo(root, "MetaPed Status", "1.0.2.1 live MetaPed engine.", [this]() { return wardrobe_.statusText(); });
    addAction(root, "Take Off Everything", "Saves exact worn clothes (12-byte keys) then strips covering & accessories.", [this]() { wardrobe_.takeOffEverything(); }, "STRIP");
    addAction(root, "Put Clothes Back", "Re-equips the exact outfit saved before Take Off Everything and rebuilds look.", [this]() { wardrobe_.putClothesBack(); }, "RESTORE");
    addAction(root, "Rebuild Look Only", "Rebuilds ped look via MetaPed outfit collection (refreshes body hiding).", [this]() { wardrobe_.rebuildWardrobeLook(); }, "FIX");
    addAction(root, "Wear Item by Hash...", "Type any clothing/hair/accessory hex hash.", [this]() { wardrobe_.promptWearByHash(); }, "HASH");
    addAction(root, "Search Wardrobe (6,311)...", "Filter all 6,311 clothing & cosmetic items.", [this]() {
        ui_.openTextPrompt("Search wardrobe (e.g. hoodie, glasses, tattoo):", wardrobeQuery_, [this](const std::string& q) {
            wardrobeQuery_ = q;
            ui_.openPage("wardrobe_search");
        }, 32);
    }, "FIND");
    addSub(root, "Wearing Now (Remove)", "Inspect live worn MetaPed pieces & remove individually.", "wardrobe_wearing");
    addSub(root, "Saved Outfits", "Save, re-wear, and delete outfits (outfits.ini).", "wardrobe_outfits",
           std::to_string(wardrobe_.savedOutfits().size()));
    addSub(root, "Body Shape (36 Sliders)", "Chest, belly, hips, legs, arms, back + size (100..125%).", "bodyshape", "36");
    addDivider(root, "CLOTHING (31 CATEGORIES)");
    for (const auto& c : WardrobeAndBody::categories(0)) {
        std::string pid = "wardrobe_cat_" + std::to_string(c.idx);
        MenuPage sub; sub.id = pid; sub.title = c.name;
        for (const auto& it : WardrobeAndBody::itemsInCategory(c.idx, 220)) {
            uint32_t h = it.id; std::string nm = it.label;
            addAction(sub, nm, "Equip live MetaPed item.", [this, h, nm]() { wardrobe_.wearItemHash(h, nm); }, "WEAR");
        }
        ui_.registerPage(std::move(sub));
        addSub(root, c.name, "Browse " + std::string(c.name) + ".", pid, std::to_string(c.count));
    }
    addDivider(root, "HAIR & BODY (12 CATEGORIES)");
    for (const auto& c : WardrobeAndBody::categories(1)) {
        std::string pid = "wardrobe_cat_" + std::to_string(c.idx);
        MenuPage sub; sub.id = pid; sub.title = c.name;
        for (const auto& it : WardrobeAndBody::itemsInCategory(c.idx, 220)) {
            uint32_t h = it.id; std::string nm = it.label;
            addAction(sub, nm, "Equip live MetaPed item.", [this, h, nm]() { wardrobe_.wearItemHash(h, nm); }, "WEAR");
        }
        ui_.registerPage(std::move(sub));
        addSub(root, c.name, "Browse " + std::string(c.name) + ".", pid, std::to_string(c.count));
    }
    ui_.registerPage(std::move(root));

    MenuPage wsr;
    wsr.id = "wardrobe_search";
    wsr.title = "Wardrobe Search";
    wsr.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        auto hits = WardrobeAndBody::searchItems(wardrobeQuery_, 100);
        if (hits.empty()) { addInfo(pg, "No matches", wardrobeQuery_, []() { return "0"; }); return; }
        for (const auto& it : hits) {
            uint32_t h = it.id; std::string nm = it.label;
            addAction(pg, nm, "Equip live MetaPed item.", [this, h, nm]() { wardrobe_.wearItemHash(h, nm); }, "WEAR");
        }
    };
    ui_.registerPage(std::move(wsr));

    MenuPage wn;
    wn.id = "wardrobe_wearing";
    wn.title = "Wearing Now";
    wn.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        auto pieces = wardrobe_.readWornPieces();
        if (pieces.empty()) { addInfo(pg, "No removable items read", "Requires live 1.0.2.1 MetaPed.", []() { return "0"; }); return; }
        for (const auto& wp : pieces) {
            char b[32]; std::snprintf(b, sizeof(b), "Item 0x%08X", wp.item);
            uint32_t h = wp.item; std::string nm = b;
            addAction(pg, nm, "Category " + wp.catName + " — press Enter to remove.", [this, h, nm]() {
                wardrobe_.takeOffItemHash(h, nm);
                ui_.requestPageRebuild("wardrobe_wearing");
            }, wp.catName);
        }
    };
    ui_.registerPage(std::move(wn));

    MenuPage of;
    of.id = "wardrobe_outfits";
    of.title = "Saved Outfits";
    of.onOpen = [this](MenuPage& pg) {
        pg.items.clear();
        addAction(pg, "+ Save Current Outfit...", "Saves currently worn MetaPed item hashes.", [this]() {
            ui_.openTextPrompt("Outfit name:", "Custom Fit", [this](const std::string& nm) {
                wardrobe_.saveCurrentOutfit(nm);
            }, 32);
        }, "SAVE");
        const auto& list = wardrobe_.savedOutfits();
        for (size_t i = 0; i < list.size(); ++i) {
            addAction(pg, "Wear: " + list[i].name, std::to_string(list[i].pieces.size()) + " pieces.",
                      [this, i]() { wardrobe_.applySavedOutfit(i); }, "WEAR");
            addAction(pg, "Delete: " + list[i].name, "Removes outfit from outfits.ini.",
                      [this, i]() { wardrobe_.deleteSavedOutfit(i); }, "DEL");
        }
    };
    ui_.registerPage(std::move(of));

    // Body Shape (36 sliders + Size)
    MenuPage bs;
    bs.id = "bodyshape";
    bs.title = "Body Shape";
    auto& bst = wardrobe_.bodyState();
    addInfo(bs, "Status", "1.0.2.1 parameter store (Jason & Lucia).", [this]() { return wardrobe_.bodyShapeStatus(); });
    addFloat(bs, "Body Size (%)", "100% own size up to 125% taller/larger.", &bst.sizePct, 100.0f, 125.0f, 1.0f, "%.0f%%",
             [this](float) { wardrobe_.applyBodyShapeNow(); });
    addAction(bs, "Apply Body Shape Now", "Writes active sliders to ped parameter store.", [this]() { wardrobe_.applyBodyShapeNow(); }, "APPLY");
    addAction(bs, "Reset All Sliders", "Resets every body slider & size to default.", [this]() { wardrobe_.resetBodyShape(); }, "RESET");
    const auto& gnames = WardrobeAndBody::bodyGroupNames();
    const auto& sliders = WardrobeAndBody::bodySliders();
    for (int g = 0; g < int(gnames.size()); ++g) {
        std::string pid = "bs_grp_" + std::to_string(g);
        MenuPage sub; sub.id = pid; sub.title = gnames[g];
        for (size_t i = 0; i < sliders.size() && i < 36; ++i) {
            if (sliders[i].group != g) continue;
            addFloat(sub, sliders[i].label, "Adjust body morph parameter.", &bst.values[i], -0.5f, 1.5f, 0.05f, "%.2f",
                     [this](float) { wardrobe_.applyBodyShapeNow(); });
        }
        ui_.registerPage(std::move(sub));
        addSub(bs, gnames[g], "Edit " + gnames[g] + " sliders.", pid);
    }
    ui_.registerPage(std::move(bs));
}

void MenuBuilder::buildDrivetrainPage() {
    auto& dt = drivetrain_.state();
    MenuPage p;
    p.id = "veh_drivetrain";
    p.title = "Drivetrain & Manual Gearbox";

    addInfo(p, "Status", "1.0.2.1 gearbox component status.", [this]() { return drivetrain_.statusText(); });
    addToggle(p, "Enable Drivetrain Module", "Reads live RPM, gear, redline & enables manual mode.", &dt.enabled);
    addToggle(p, "Manual Transmission Mode", "Hold gears & shift manually (hotkey: Numpad /).", &dt.manualMode);
    addToggle(p, "Show Tachometer HUD", "Draws digital gear, RPM bar & shift light.", &dt.showTachHud);
    addChoice(p, "Shift Key Preset", "Shift Up / Down keys when menu is closed.", &dt.keyPreset, DrivetrainLite::keyPresetNames());
    addAction(p, "Shift Up", "Shifts up one gear.", [this]() { drivetrain_.shiftUp(); });
    addAction(p, "Shift Down", "Shifts down one gear (or Reverse).", [this]() { drivetrain_.shiftDown(); });
    addAction(p, "Toggle Neutral (N)", "Opens clutch into free-rev neutral.", [this]() { drivetrain_.toggleNeutral(); });
    addFloat(p, "Final Drive Multiplier", "0.70x taller top speed to 1.40x shorter acceleration.", &dt.finalDriveMul, 0.70f, 1.40f, 0.02f, "%.2fx");
    addToggle(p, "Truck Range / Splitter", "Enables Low Range & Split High final-drive scaling.", &dt.rangeSplitter);
    addToggle(p, "Low Range (1.38x)", "Shortens gearing for heavy loads/climbing.", &dt.lowRange);
    addToggle(p, "Split High (0.88x)", "Extends overdrive gearing.", &dt.splitHigh);

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildAboutPage() {
    MenuPage p;
    p.id = "about";
    p.title = "About & Runtime";

    addInfo(p, "Plugin", "", []() { return "Vicefart 0.5.6 (Offline)"; });
    addInfo(p, "Wardrobe Catalog", "", []() { return "6311"; });
    addInfo(p, "Memory Helpers", "", [this]() { return extras_.buildSupportText(); });
    addInfo(p, "ViceHook Version", "", []() {
        uint32_t v = getHookVersion();
        char b[32];
        std::snprintf(b, sizeof(b), "%u.%u.%u", (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
        return std::string(b);
    });
    addInfo(p, "Game Build", "", []() {
        char b[64] = {};
        getGameBuildName(b, sizeof(b));
        return b[0] ? std::string(b) : "Unknown";
    });
    addInfo(p, "Bound Natives", "", []() { return std::to_string(getNativeCount()); });
    addInfo(p, "Vehicles", "", [this]() { return std::to_string(catalog_.vehicles().size()); });
    addInfo(p, "Weapons", "", [this]() { return std::to_string(catalog_.weapons().size()); });
    addInfo(p, "Peds", "", [this]() { return std::to_string(catalog_.peds().size()); });
    addInfo(p, "Objects", "", [this]() { return std::to_string(catalog_.objects().size()); });
    addInfo(p, "Items Catalog", "", []() { return "1627"; });
    addInfo(p, "Animations Catalog", "", []() { return "1424"; });
    addInfo(p, "Landmarks", "", [this]() { return std::to_string(catalog_.locations().size()); });

    ui_.registerPage(std::move(p));
}

void MenuBuilder::buildCreditsPage() {
    MenuPage p;
    p.id = "credits";
    p.title = "Credits";

    addDivider(p, "VICEFART TEAM");
    addAction(p, "Creator (Discord)", "Click / Enter to copy @lucasrrra to clipboard.", [this]() {
        const char* tag = "@lucasrrra";
        if (OpenClipboard(nullptr)) {
            EmptyClipboard();
            size_t len = std::strlen(tag) + 1;
            if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, len)) {
                if (void* dst = GlobalLock(mem)) {
                    std::memcpy(dst, tag, len);
                    GlobalUnlock(mem);
                    SetClipboardData(CF_TEXT, mem);
                }
            }
            CloseClipboard();
        }
        ui_.pushToast("Copied Discord Tag", "@lucasrrra copied to clipboard.", ToastKind::Success, 2.6f);
    }, "@lucasrrra");
    addInfo(p, "AI Co-Builder", "Design, debugging, reverse engineering notes, and code.", []() {
        return "Gemini Helium Xhigh";
    });
    addInfo(p, "Edition", "Offline singleplayer story-mode mod menu.", []() {
        return "Vicefart 0.5.6";
    });
    addInfo(p, "Target Build", "GTA VI Xbox Series build check.", []() {
        return "1.0.2.1";
    });

    addDivider(p, "OPEN-SOURCE & RESEARCH");
    addInfo(p, "ViceHook SDK (MIT)", "Ethan Aldrich / 0x000NULL/vicehook — loader, overlay & SDK.", []() {
        return "0x000NULL";
    });
    addInfo(p, "Kerosene (MIT)", "ACDevkit & contributors — catalogs, offsets & proven patterns.", []() {
        return "ACDevkit";
    });
    addInfo(p, "bcpack-rs / silicon-rans", "Ahmet Dedeler (MIT/Apache-2.0) & Microsoft (MIT) — BCPack BC1/BC7.", []() {
        return "MIT / Apache-2.0";
    });
    addInfo(p, "NativeDB (CC BY 4.0)", "Community native names & IDs embedded in natives.h.", []() {
        return "CC BY 4.0";
    });
    addInfo(p, "Build 1.0.2.1 Research", "KillianG (gta6-mod-sdk), letilav0 (VISE), oakboat, KLVS, Z-ROX, fxceless.", []() {
        return "Community";
    });

    addDivider(p, "RUNTIME");
    addSub(p, "About & Runtime Stats", "ViceHook version, game build, native count & loaded catalogs.", "about");

    ui_.registerPage(std::move(p));
}

}  // namespace vf
