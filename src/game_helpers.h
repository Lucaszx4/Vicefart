#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "types.h"

namespace vf::game {

bool nativeOk(uint64_t nid);

// Player & entities
Ped me();
int playerIndex();
Vehicle currentVehicle();
bool isDriver();
Entity mover();
bool exists(const Entity& e);
bool isPed(const Entity& e);
bool isVehicle(const Entity& e);
Vector3 coords(const Entity& e);
bool pedBonePos(const Ped& p, bool chest, Vector3* out);
float heading(const Entity& e);
Vector3 vec(float x, float y, float z);
float dist(Vector3 a, Vector3 b);
void teleportImmediate(const Entity& e, Vector3 p);
bool deleteEntity(Entity& e);

// Ground, water, raycast, screen projection
bool groundZ(Vector3 at, float* z);
bool waterAt(float x, float y, float ground, float* out);
bool aimHit(Vector3* at, Entity* hitEnt);
// Returns: 0 unknown/failed, 1 clear, 2 hit
int losProbe(Vector3 from, Vector3 to, const Entity& ignore, Vector3* hitAt, Entity* hitEnt);
Ped aimedPed();
bool worldToScreen(Vector3 p, float* sx, float* sy);
float windowAspect();

// Weapon helpers
uint32_t heldWeapon(const Ped& p);
bool isWeaponGun(uint32_t w);
void fireBullet(Vector3 from, Vector3 to, int damage, uint32_t weapon, const Ped& owner);

// Rotation units (auto-learned in game so noclip/freecam/guns work cleanly)
bool rotIsDegrees();
void learnRotationUnits();
Vector3 rotToDir(Vector3 rot);

// 64-bit model & hashing helpers
uint64_t modelOf(const Entity& e);
bool modelIsBoat(uint64_t key);
bool modelIsPlane(uint64_t key);
bool modelIsHeli(uint64_t key);
bool modelIsBike(uint64_t key);
bool roadVehicle(const Vehicle& v);
bool modelValid(uint64_t key);
bool loadModel(uint64_t key, int timeoutMs = 4000);
void releaseModel(uint64_t key);
uint32_t joaat(const char* s);

// Spawn helpers (call from worker fiber!)
bool createPedAt(uint64_t key, Vector3 pos, float headingRad, Ped* out);
bool createObjectAt(uint64_t key, Vector3 pos, bool dynamicObj, Entity* out);

// World pool queries (worldGetAll when healthy, automatic managed-array GET_PED_NEARBY_* fallback)
std::vector<Ped> nearbyPeds(float radius, int maxCount = 48);
std::vector<Vehicle> nearbyVehicles(float radius, int maxCount = 32);
std::vector<Ped> pedsNear(const Ped& who, int maxCount = 16);
std::vector<Vehicle> vehiclesNear(const Ped& who, int maxCount = 16);
std::vector<Entity> nearbyObjects(float radius, int maxCount = 32);
bool isPoolBroken(int vhWorldKind);

// Model changer helper (CHANGE_PLAYER_PED)
bool changePlayerPed(const Ped& target, bool fresh);

// Build info helpers for strict 1.0.2.1 memory features
uintptr_t gameBase();
bool isBuild1021();
bool readPEBuild(uintptr_t base, uint32_t* stamp, uint32_t* imageSize);

}  // namespace vf::game
