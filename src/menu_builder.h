#pragma once
#include "config.h"
#include "data_catalog.h"
#include "drivetrain_lite.h"
#include "features.h"
#include "sandbox_and_builds.h"
#include "story_stats.h"
#include "ui_renderer.h"
#include "vehicle_extras.h"
#include "visuals.h"
#include "wardrobe_and_body.h"
#include "world_hooks.h"
#include "world_life.h"

namespace vf {

class MenuBuilder {
public:
    MenuBuilder(ConfigManager& cfg, DataCatalog& catalog, Features& features,
                Visuals& visuals, VehicleExtras& vehExtras, WorldLife& worldLife,
                SandboxAndBuilds& extras, StoryStats& storyStats, WorldHooks& worldHooks,
                WardrobeAndBody& wardrobe, DrivetrainLite& drivetrain, UiRenderer& ui);

    void buildAll();
    void rebuildSearchResults(const std::string& query);

private:
    void buildHomePage();
    void buildFavoritesPage();
    void buildSelfPage();
    void buildStoryAndWalletPages();
    void buildWardrobeAndBodyPages();
    void buildVehiclePage();
    void buildDrivetrainPage();
    void buildVehicleSpawnerPages();
    void buildWeaponPages();
    void buildTeleportPages();
    void buildWorldPage();
    void buildVisualsPage();
    void buildNpcPage();
    void buildBodyguardsPage();
    void buildAnimationsPages();
    void buildItemsPages();
    void buildHashSpawnerPage();
    void buildSpoonerPage();
    void buildPedSpawnerPages();
    void buildObjectSpawnerPages();
    void buildSearchPage();
    void buildSettingsPage();
    void buildThemePage();
    void buildAboutPage();
    void buildCreditsPage();
    void turnEverythingOff();

    ConfigManager& cfg_;
    DataCatalog& catalog_;
    Features& features_;
    Visuals& visuals_;
    VehicleExtras& vehExtras_;
    WorldLife& worldLife_;
    SandboxAndBuilds& extras_;
    StoryStats& storyStats_;
    WorldHooks& worldHooks_;
    WardrobeAndBody& wardrobe_;
    DrivetrainLite& drivetrain_;
    UiRenderer& ui_;

    int openKeyChoiceIdx_ = 0;
    int posPresetIdx_ = 0;
    std::string animQuery_;
    std::string itemQuery_;
    std::string wardrobeQuery_;
};

}  // namespace vf
