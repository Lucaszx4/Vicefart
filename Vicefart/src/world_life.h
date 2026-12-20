#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "config.h"
#include "data_catalog.h"
#include "types.h"
#include "ui_renderer.h"

namespace vf {

struct AnimGroupInfo { int idx; const char* name; int count; };
struct AnimItemInfo { uint32_t hash; const char* name; int group; };
struct GameItemInfo { uint32_t hash; const char* name; const char* desc; int cat; };

struct HashRecentEntry {
    int kind = 0;  // 1 veh, 2 ped, 3 obj, 4 weapon, 5 part, 6 item
    uint64_t value = 0;
    std::string label;
};

struct WorldLifeState {
    // Animations
    int animTarget = 0;  // 0 You, 1 Nearest Ped, 2 Everyone Nearby
    int animMethod = 0;  // 0 In Place, 1 At Position
    bool animIntro = true;

    // Bodyguards
    bool bgInvincible = true;
    int bgWeaponPreset = 0;  // 0 Assault, 1 Shotgun, 2 SMG, 3 Pistol, 4 RPG, 5 Melee
    float bgFollowDist = 3.0f;

    // NPC Inspector
    int npcRadius = 40;
    bool npcMarker = true;
    bool npcLockTasks = true;

    // Items
    int itemGiveAmount = 1;
    bool itemMarkFound = true;

    // Hash spawner
    int hashForceKind = 0;  // 0 Auto, 1 Vehicle, 2 Ped, 3 Object, 4 Weapon, 5 Part, 6 Item

    // Spooner
    bool spoonerActive = false;
    float spoonerSpeed = 1.5f;
    float spoonerDist = 8.0f;
    bool spoonerFreezeNew = true;
};

class WorldLife {
public:
    WorldLife(ConfigManager& cfg, DataCatalog& cat, UiRenderer& ui);

    void init();
    void tick(float dt, double now, bool menuOpen);
    void render(bool cleanMode);
    void onUnload();
    void turnOffAll();

    WorldLifeState& state() { return st_; }
    const WorldLifeState& state() const { return st_; }

    // Animations (1,424 scenarios)
    static std::vector<AnimGroupInfo> animGroups();
    static std::vector<AnimItemInfo> animsInGroup(int group);
    static std::vector<AnimItemInfo> searchAnims(const std::string& q, int maxOut = 80);
    void playAnimation(uint32_t hash, const std::string& name);
    void stopAnimation();
    void replayLastAnimation();
    void playRandomAnimation();

    // Items (1,627 story items)
    static std::vector<std::string> itemCategories();
    static std::vector<GameItemInfo> itemsInCategory(int cat);
    static std::vector<GameItemInfo> searchItems(const std::string& q, int maxOut = 80);
    void giveCatalogItem(uint32_t hash, const std::string& name);

    // Bodyguards
    void spawnBodyguard(uint64_t modelKey = 0, const std::string& label = "Bodyguard");
    void teleportGuardsToMe();
    void healGuards();
    void attackAimedWithGuards();
    void attackHostilesWithGuards();
    void clearGuardsTasks();
    void deleteAllGuards();
    int guardCount() const;
    bool isBodyguard(const Entity& e) const;
    static const std::vector<std::string>& bgWeaponNames();

    // NPC Inspector
    void npcNext(int dir);
    void npcSelectAimed();
    std::string npcStatus() const;
    void npcTeleportTo();
    void npcBringToMe();
    void npcFreeze(bool on);
    void npcKill();
    void npcRevive();
    void npcExplodeHead();
    void npcDisarm();
    void npcGiveRifle();
    void npcRecruitGuard();
    void npcBecome();
    void npcDelete();

    // Hash Spawner
    void promptAndSpawnHash();
    void runHashInput(const std::string& input);
    const std::vector<HashRecentEntry>& hashRecent() const { return hashRecent_; }
    void rerunHashRecent(size_t idx);
    static const std::vector<std::string>& hashKindNames();

    // Spooner Mode
    void setSpooner(bool on);
    void spoonerSelectAimed();
    void spoonerSpawnObject(uint64_t key, const std::string& label);
    void spoonerSpawnPed(uint64_t key, const std::string& label);
    void spoonerSpawnVehicle(uint64_t key, const std::string& label);
    void spoonerCloneSelected();
    void spoonerDropToGround();
    void spoonerToggleFreeze();
    void spoonerToggleInvincible();
    void spoonerDeleteSelected();
    void spoonerDeleteAllPlaced();
    int spoonerPlacedCount() const;
    std::string spoonerSelectedText() const;

private:
    void updateGuards(Ped me, double now);
    void updateSpooner(float dt, bool menuOpen);
    void loadHashRecent();
    void saveHashRecent() const;
    void pushHashRecent(int kind, uint64_t value, const std::string& label);
    void addGuardInternal(const Ped& p);
    void destroySpoonerCam();

    ConfigManager& cfg_;
    DataCatalog& cat_;
    UiRenderer& ui_;
    WorldLifeState st_;

    // Animations
    uint32_t lastAnimHash_ = 0;
    std::string lastAnimName_;

    // Bodyguards
    std::vector<Ped> guards_;
    double nextGuardTick_ = 0.0;

    // NPC Inspector
    std::vector<Ped> npcList_;
    Ped npcSel_{};

    // Hash Spawner
    std::vector<HashRecentEntry> hashRecent_;

    // Spooner
    int spoonerCam_ = -1;
    Vector3 spoonerPos_{};
    float spoonerYaw_ = 0.0f;
    float spoonerPitch_ = 0.0f;
    Entity spoonerSel_{};
    bool spoonerHolding_ = false;
    bool spoonerSelFrozen_ = true;
    bool spoonerSelInvinc_ = false;
    std::vector<Entity> spoonerPlaced_;
};

}  // namespace vf
