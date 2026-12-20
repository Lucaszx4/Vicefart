# Vicefart 0.5.0 — Offline Story-Mode Mod Menu for ViceHook

Vicefart is a C++17 `.asi` plugin built against the MIT-licensed **ViceHook SDK** (`0x000NULL/vicehook`) for **offline story mode** on GTA VI Xbox Series build `1.0.2.1` (`1794606036`).

> **Scope:** Offline story-mode modding only. No online/multiplayer cheats, DRM/anti-cheat bypasses, or network features.

## Hotkeys & Controls
- **Open / Close:** `Insert` (configurable under *Settings > Open / Close Key* OR edit `open_key = Insert` / `F4` / `Home` / `X` / `0xVK` directly in `mods\Vicefart\Vicefart.ini`; ViceHook's reload key is moved to `Pause` automatically on startup).
- **Layout Switch:** Click **`COMPACT` / `WIDE`** in the top header bar, change it in *Settings > Layout Mode*, or set `layout_mode = wide` / `compact` in `Vicefart.ini`.
- **First-Run Welcome Screen:** Appears on first open (`welcome_done = 0`) to pick `Wide Dashboard` or `Compact List` and toggle live previews; re-open anytime from *Settings > Show Welcome Screen*.
- **Gamepad:** `LB + D-Pad Right` toggles the menu; `D-Pad` navigates; `LB`/`RB` switches sidebar sections in Wide mode; `A` selects; `B` goes back.
- **Section Switch (Wide):** `Q` / `E` cycles sidebar sections quickly.
- **Search All:** `Tab` jumps straight to global search (menu rows, vehicles, weapons, peds, objects, landmarks, items, animations).
- **Favorites:** Press `=` on any highlighted menu row to pin/unpin it to *Favorites*.
- **Mouse:** Hover for instant previews, click sidebar/rows, scroll wheel, drag sliders, drag the header bar to move, and drag the bottom-right corner (`◢`) to resize live.

## What's New in 0.5.0
- **Modern Structured Blue Glassmorphic UI:** Complete remake inspired by the dark glass electric-blue aesthetic (`Electric Blue`, `Ice Blue`, `Cobalt`, `Leonida Cyan`, plus classic neon themes and custom `.ini` themes), custom vector hex-cube emblem, glowing selection pills, animated toggle switches, bottom-left toast notifications, and live `N ACTIVE` badge.
- **Two Switchable Layouts + Rescalability:**
  - **Wide Dashboard:** Two-column frame with grouped sidebar (`CORE` / `WORLD` / `UTILITY`), breadcrumb bar, and **embedded live Preview Card inside the menu**.
  - **Compact List:** Sleek narrow vertical list with **live Preview Card beside the menu** (flips left automatically near screen edge).
- **Live Vehicle, Weapon & Item Previews (`preview_cache.cpp`):** Uses ViceHook 0.20.0's `game-preview:v/<hex>` (and `game-picture:<name>` fallback) for GTA VI's studio vehicle/helicopter/plane/boat images (`GRID_SML_L_VEH_*` + 12 known exceptions), with crisp custom vector silhouettes + spec cards (category, model/hash, maker/caliber/fire mode, description) when no game store texture exists.
- **Fixed `worldGetAll` Ped Pool Fallback (`game_helpers.cpp`):** Diagnosed from `ViceHook.log` (`worldGetAll: the peds pool's entities can't be read` repeating 536x). Latches off failing pools automatically (eliminating log spam and frame spikes) and uses GTA VI's `GET_PED_NEARBY_PEDS` / `GET_PED_NEARBY_VEHICLES` managed-array reader + neighbor-list expansion. Fixes Silent Aim, Ped/Vehicle ESP, Radar, NPC Inspector, Sandbox toys, Riot, Clear Area, etc.
- **Rebuilt Silent Aim (`visuals.cpp`):** Ported Kerosene's proven architecture — 4 Hz scan with neighbor expansion, 15 Hz target selection, every-frame `followAimLock()` (zero lock-box flicker), aspect-ratio corrected smooth FOV circle shown whenever a gun is held (optional *Circle Only While Aiming* toggle), real `SHOOT_SINGLE_BULLET_BETWEEN_COORDS` bullets + 0.15 s delayed health fallback, plus *Direct Hit* mode and LOS check.
- **Fixed Put Clothes Back (`wardrobe_and_body.cpp`):** `Take Off Everything` now snapshots every removable worn piece with its exact 12-byte MetaPed key (`before_strip.ini`) before stripping. `Put Clothes Back` re-requests and re-equips every saved piece sequentially by exact key and triggers an outfit-collection rebuild so body occlusion matches restored clothing. Also saves/restores exact keys for *Saved Outfits* sequentially.
- **Human-Readable Config (`Vicefart.ini`):** Supports `open_key = Insert` (or `F1`–`F12`, `Home`, `End`, `PgUp`, `PgDn`, `Pause`, `Num *`, `A`–`Z`, hex), `layout_mode = wide|compact`, `show_previews = 1`, `welcome_done = 0|1`, `glass_opacity`, `wide_width`, `width`, `scale`, `pos_x`, `pos_y`.

## Features
- **Core Fiber-Safe Input Architecture:** Keyboard events queue under a mutex and execute on the main script fiber; blocking spawns, teleports, model swaps, wanted clearing, heat clearing, and hash spawns run on a dedicated worker fiber (`scriptRegisterAdditionalThread`).
- **Self / Player:** Heal & fill all 6 vitals, Armour Vest (`standard_player_armour`), Clean Player, God Mode, Fast Health Regen, Infinite Stamina, Infinite Focus, No Ragdoll, No Vehicle Ejection, Super Run (1–5x feed-forward controller), Super Jump (2–50 m + forward 45° + explosive landing), Invisible, Freeze Position, Noclip / Free-Fly (WASD + Space/Ctrl + Shift/Alt + Gamepad sticks), Model Changer + Restore Original Character, Story Cash (Wallet / Stash / BuckMe Checking / Custom Amount / `playercash`).
- **Wanted Level & Police Heat:** 0–6 stars (auto-enables 6-star cap), full Clear Wanted (holds cap 0 for 1 s), Lock Wanted, Never Wanted, Police Ignore, Everyone Ignores, plus **Clear Police Heat & Profiling Icons** (chunked memory scan, build `1.0.2.1` verified + SEH).
- **Weapons (130 Catalog) & Aim Assist:** All 130 story weapons, 4 loadouts, Refill/Infinite Ammo, No Reload, One-Hit Kill, 5 Impact Gun modes (Explosive, Incendiary, Teleport, Delete, Force), plus Offline Silent Aim Assist (FOV box, head/chest toggle).
- **Vehicle Suite:** Full spawner (reusing `mods\Kerosene\vehicles.txt` when present), Spawn Inside, Delete Previous, Repair/Wash, Auto Repair, God Mode, Bulletproof Tyres, Engine/Tank Fireproof, No Explode on Contact, Doors & Windows controls, Engine On/Off, Flip, Delete, Street Tune, Engine Power (x1–x50), Top Speed %, Downforce Grip, Brake Power, Vehicle Jump (1–10 m), Horn Boost, Rocket Boost, Zero Gravity, Police Siren Parts, Siren Without Driver, Muted Siren, Simulated/Infinite Fuel, **Mod Shop & Paint** (reads `Kerosene\vehicle_parts.txt` & `vehicle_model_parts.txt`, Full Upgrade, Paint presets, Rainbow cycle, Dirt slider, Remove Tracker), **Saved Vehicles** (`saved_vehicles.ini`), and **Auto Drive** (GPS route `0x4000000`, Wander, Calm/Fast/Aggressive/Off-Road, boat/heli/plane pilot tasks).
- **Teleport:** Safe collision-streaming Waypoint warp (ground & water check), Custom XYZ prompt, Undo Last Teleport, Nudges, Named Saved Locations (`saved_places.ini`, add & delete), and 1,400+ landmark regions.
- **World & Weather:** 168 GTA VI `am_*` weather types, Keep Weather, Rain (`w_mod_precip_*`), Wind, Snow (`w_mod_misc_hail`), **Fix Game Weather (`1.0.2.1` byte-verified patch + stuck-weather release)**, Clock & Date (`SET_CLOCK_DATE`), Freeze Clock, Slow-Mo, Gravity, Traffic/Ped Density (with trains/boats sweep at None), Freeze Traffic/Peds, Riot Mode, Peds Flee, No Random Police, Clear Area + Keep Clear + Spare Missions, Reveal Whole Map (2x confirm), Timecycle Filters, Force Mission Fail (2x confirm).
- **Spawners, Items (1,627), Animations (1,424), Bodyguards & NPC Inspector:**
  - **Hash Spawner** (`spawn_by_hash.ini` recent list): 64-bit model keys, 32-bit hex/decimal hashes, or names (`modelKey64` / `joaat`).
  - **Item Spawner:** 1,627 story inventory items across 15 categories with search & collectable registry mark-found.
  - **Animations / Scenarios:** 1,424 scenario animations across 19 groups (You / Nearest Ped / Everyone Nearby, In Place / At Position, Intro, Random, Search).
  - **Bodyguards:** Up to 7 loyal armed guards with weapon presets, invincible toggle, follow formation, attack aimed/hostiles, regroup, heal, dismiss.
  - **NPC Inspector:** Scan, Next/Prev/Aimed select, overhead marker, TP To/Bring, Freeze, Revive, Kill, Explode Head, Disarm, Give Rifle, Recruit Guard, Play As NPC, Delete.
- **Visuals & ESP:** Crisp `drawLine`-based Ped ESP & Vehicle ESP (corners/full box, health bars, distances, tracers, off-screen arrows), Rotating 2D Radar, Waypoint 3D Marker, Custom Crosshair, Digital Speedometer (MPH/KM/H/M/S + Peak), **Hide From Capture** (`SetWindowDisplayAffinity`), Show ESP In Clean Mode.
- **Spooner Mode:** Free-cam detached placement & grab editor (WASD + Space/Ctrl, Arrows look, Q/E rotate, Z/X distance, spawn/clone/drop/freeze/invincible/delete).
- **Sandbox Toys (22):** Shockwave, Force Field, Tornado, Black Hole, Telekinesis, Super Punch, Ground Slam, Ignition Touch, Chain Explosions, Zombie Mode, Vehicle Gun, Freeze Gun, Gravity Gun, Ragdoll Gun, Gravity Inverter, Low-Grav Cars, Car Rain, Ped Rain, Meteor Shower, Fire Trail, Earthquake, Ejector Seat, Dash.
- **Creator & Camera:** Freecam (keyboard + gamepad sticks, script cam + noclip fallback), First Person Camera (FOV slider), Ghost Observer, Clean Recording Mode.
- **Wardrobe & Body Shape (6,311 Catalog):** Direct live MetaPed wardrobe (`wardrobe_catalog.inc`, 31 clothing + 12 hair/body categories, Search, Wear by Hash, Wearing Now remove, Take Off Everything, Rebuild Look, Saved Outfits in `outfits.ini`) + **Body Shape** (36 parameter-store sliders + Body Size `100..125%`).
- **Jason & Lucia / Exact Economy (`1.0.2.1`):** **Exact Wallet & BuckMe** (signature-checked inventory walk + wallet/bank transactions working from `$0`, Wallet `$20k` cap, Stash readout, Lock Wallet/BuckMe), **Relationship Meter** (`0..100` + Lock), **Criminal Profile** (Professional/Hardened/Violent/Psycho/Irredeemable + Score + Lock), and **Training Levels** (Strength/Cardio/Focus VM scanner + `+10` max HP/stamina + Lock).
- **World Hooks (`1.0.2.1`):** **Sprint Indoors** (config flag `535`) and **No Restricted Areas** (byte-verified detours: Use Weapons, Attack Anyone, Spare Story Characters, Steal Cars).
- **Manual Drivetrain & Tachometer HUD (`1.0.2.1`):** Real gearbox memory module — Auto/Manual mode (`Numpad /`), Shift Up/Down (`E`/`Q`, `Numpad 9`/`7`, `R`/`F`, `+/-`), Neutral (`N`), Final Drive Multiplier (`0.70–1.40x`), Range/Splitter scaling, digital RPM/gear/shift-light HUD, safe unload handoff.
- **Theme Studio & Settings:** Built-in neon palettes + custom `.ini` themes in `mods\Vicefart\themes\`, layout/scale/HUD toggles, `Turn Everything Off`, `Vicefart.ini` persistence.

## Installation (Vodka / ViceHook)
1. Ensure `ViceHook.dll` is enabled inside your launcher's `mods\` folder (e.g. `C:\Users\lcs\Desktop\vodka-win64\mods\ViceHook.dll`).
2. Copy `build\Vicefart.asi` into `mods\Vicefart.asi`.
3. Optional: keep `mods\Kerosene\` data files in place so Vicefart automatically reuses `vehicles.txt`, `peds.txt`, `objects.txt`, `locations.txt`, `vehicle_parts.txt`, and `vehicle_model_parts.txt`.
4. Launch the game and press **`Insert`** (or `LB + D-Pad Right`).

## Building
```bat
build.bat
```
Requires MSVC x64 Build Tools (VS 2022 or VS 18) and `sdk\lib\ViceHook.lib`.

## Credits
See [NOTICE.md](NOTICE.md) for MIT/CC BY 4.0 credits (`ViceHook`, `Kerosene`, `NativeDB`).
