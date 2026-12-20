#pragma once
// Minimal adapter letting Kerosene's byte-verified 1.0.2.1 restricted.cpp compile
// cleanly inside Vicefart without pulling in Kerosene's UI/settings framework.
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>
#include "game_helpers.h"
#include "main.h"
#include "murmur3.h"
#include "natives.h"

#define KEROSENE_GAME_BUILD 1794606036u
#define KEROSENE_GAME_BUILD_STR "1.0.2.1"

namespace vf::kcompat {

namespace i18n {
inline std::string tr(const char* s) { return s ? std::string(s) : std::string(); }
}

namespace util {
inline void log(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    logLine(buf);
}
inline void notify(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    showNotification(buf);
}
inline std::string fmt(const char* f, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    return buf;
}
inline uint32_t joaat(const char* s) { return vf::game::joaat(s); }
inline bool onPluginUnload(void (*)()) { return true; }
}  // namespace util

namespace game {
using vf::game::exists;
using vf::game::me;
using vf::game::coords;
using vf::game::nearbyPeds;
inline Entity aimedEntity() {
    Entity hit{};
    if (PLAYER::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(vf::game::playerIndex(), reinterpret_cast<Any>(&hit)) && exists(hit)) {
        return hit;
    }
    Vector3 at{};
    if (vf::game::aimHit(&at, &hit) && exists(hit)) return hit;
    return Entity{};
}
}  // namespace game

namespace ui {
struct DummyMenu {
    DummyMenu& toggle(const char*, bool*, const char*, void (*)()) { return *this; }
    DummyMenu& exp() { return *this; }
    DummyMenu& info(const char*, const char*, std::string (*)()) { return *this; }
    DummyMenu& link(const char*, int, const char*) { return *this; }
    DummyMenu& val(std::string (*)()) { return *this; }
    DummyMenu& markNew(const char*) { return *this; }
};
inline int create(const char*, const char*) { return 0; }
inline DummyMenu& get(int) { static DummyMenu d; return d; }
}

}  // namespace vf::kcompat
