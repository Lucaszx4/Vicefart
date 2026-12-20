#include "preview_cache.h"
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <utility>
#include "game_helpers.h"
#include "main.h"
#include "murmur3.h"
#include "ttpf.h"
#include "ui_draw.h"

namespace vf {

namespace {

std::string toLowerCopy(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string toUpperCopy(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = char(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

std::wstring findTtpfPath() {
    wchar_t buf[1024] = {};
    auto tryDir = [&](const std::wstring& dir) -> std::wstring {
        if (dir.empty()) return L"";
        std::wstring p = dir;
        if (!p.empty() && p.back() != L'\\' && p.back() != L'/') p += L'\\';
        p += L"data\\ttdb\\ui\\ttdb_ui.ttpf";
        DWORD attr = GetFileAttributesW(p.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) return p;
        return L"";
    };
    if (GetEnvironmentVariableW(L"VICEHOOK_GAME_DIR", buf, 1024) > 0) {
        std::wstring p = tryDir(buf);
        if (!p.empty()) return p;
    }
    if (GetEnvironmentVariableW(L"APPDATA", buf, 1024) > 0) {
        std::wstring cfgPath = std::wstring(buf) + L"\\app.skuza.vodka\\launcher-config.json";
        HANDLE h = CreateFileW(cfgPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            char json[8192] = {};
            DWORD rd = 0;
            ReadFile(h, json, sizeof(json) - 1, &rd, nullptr);
            CloseHandle(h);
            std::string s(json, rd);
            for (const char* key : {"\"gameDir\"", "\"game_dir\""}) {
                size_t k = s.find(key);
                if (k == std::string::npos) continue;
                size_t colon = s.find(':', k);
                if (colon == std::string::npos) continue;
                size_t q1 = s.find('"', colon + 1);
                if (q1 == std::string::npos) continue;
                std::string raw;
                for (size_t i = q1 + 1; i < s.size(); ++i) {
                    if (s[i] == '\\' && i + 1 < s.size()) {
                        raw.push_back(s[++i]);
                    } else if (s[i] == '"') {
                        break;
                    } else {
                        raw.push_back(s[i]);
                    }
                }
                int wn = MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), -1, nullptr, 0);
                if (wn > 1) {
                    std::wstring wdir(size_t(wn - 1), L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), -1, wdir.data(), wn);
                    std::wstring p = tryDir(wdir);
                    if (!p.empty()) return p;
                }
            }
        }
    }
    return L"";
}

bool containsCI(const std::string& hay, const char* needleLower) {
    return toLowerCopy(hay).find(needleLower) != std::string::npos;
}

void drawRoundedBorder(float x, float y, float w, float h, float th, uint32_t col) {
    drawRect(x, y, w, th, col);
    drawRect(x, y + h - th, w, th, col);
    drawRect(x, y + th, th * 0.5625f, h - 2.0f * th, col);
    drawRect(x + w - th * 0.5625f, y + th, th * 0.5625f, h - 2.0f * th, col);
}

void drawWrappedSimple(const std::string& text, float x, float y, float maxW,
                       float size, float lineH, uint32_t col, int maxLines) {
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
            drawTextFont(cur.c_str(), x, y + float(line) * lineH, size, col, 0, 0);
            cur = word;
            ++line;
        } else {
            cur = cand;
        }
        i = (sp < text.size()) ? sp + 1 : sp;
    }
    if (!cur.empty() && line < maxLines) {
        drawTextFont(cur.c_str(), x, y + float(line) * lineH, size, col, 0, 0);
    }
}

void drawTagChip(const char* txt, float x, float y, float h, float fontSize,
                 uint32_t bg, uint32_t border, uint32_t fg) {
    float tw = getTextWidthFont(txt, fontSize, 2);
    float padX = 0.0045f;
    float cw = tw + padX * 2.0f;
    float r = h * 0.35f;
    draw::fillRoundRect(x, y, cw, h, r, bg, 3);
    draw::strokeRoundRect(x, y, cw, h, r, 0.0008f, border, 3);
    drawTextFont(txt, x + cw * 0.5f, y + (h - fontSize) * 0.42f, fontSize, fg, 1, 2);
}

// Helper to draw a closed filled polygon scaled to box (cx, cy, w, h) from normalized [-1..1] pairs.
void polyNorm(float cx, float cy, float w, float h, const float* nxy, int count, uint32_t col) {
    if (count < 3 || count > 32) return;
    float pts[64];
    for (int i = 0; i < count; ++i) {
        pts[i * 2] = cx + nxy[i * 2] * (w * 0.5f);
        pts[i * 2 + 1] = cy + nxy[i * 2 + 1] * (h * 0.5f);
    }
    drawPoly(pts, count, col);
}

void lineNorm(float cx, float cy, float w, float h, float x1, float y1, float x2, float y2,
              float thick, uint32_t col) {
    drawLine(cx + x1 * (w * 0.5f), cy + y1 * (h * 0.5f),
             cx + x2 * (w * 0.5f), cy + y2 * (h * 0.5f), thick, col);
}

}  // namespace

std::string PreviewCache::vehicleTextureName(const std::string& modelName) {
    std::string low = toLowerCopy(modelName);
    static const std::pair<const char*, const char*> kExceptions[] = {
        {"cometretro", "GRID_SML_L_VEH_COMET_RETRO"},
        {"italirsx", "GRID_SML_L_VEH_ITALI_RSX"},
        {"wymankitcar", "GRID_SML_L_VEH_WYMAN_KITCAR"},
        {"216cstreamer", "GRID_SML_L_VEH_216C_STREAMER"},
        {"comet7", "GRID_SML_L_VEH_COMET7_EXCON_MOTEL_SALTON_PRESET1"},
        {"gauntlet5", "GRID_SML_L_VEH_GAUNTLET5_EXCON_SHIPPINGCONTAINER_PRESET1"},
        {"tulip2", "GRID_SML_L_VEH_TULIP2_CMP_S4S_IMPORTGARAGE_PRESET01"},
        {"baller8", "GRID_SML_L_VEH_BALLER8_UNIQUE_WASHINGTONBEACH_BLACK_PRESET1"},
        {"coastguard", "GRID_SML_L_VEH_COASTGUARD_POLICE"},
        {"polmav", "GRID_SML_L_VEH_POLMAV_UNIQUE_POLICESPECIAL_PRESET1"},
        {"digger", "GRID_SML_L_VEH_DIGGER_BUCKET"},
        {"taco", "GRID_SML_L_VEH_TACO_TRUCK"},
    };
    for (const auto& [m, n] : kExceptions) {
        if (low == m) return n;
    }
    return "GRID_SML_L_VEH_" + toUpperCopy(modelName);
}

std::string PreviewCache::weaponTextureName(const PreviewInfo& info) {
    if (info.kind != PreviewKind::Weapon) return "";
    const std::string cat = toLowerCopy(info.category);
    const std::string nm = toLowerCopy(info.title);
    const std::string meta = toLowerCopy(info.meta);
    const std::string desc = toLowerCopy(info.desc);

    auto has = [&](const std::string& hay, const char* needle) {
        return hay.find(needle) != std::string::npos;
    };

    if (cat == "pistols") {
        if (has(nm, "klose") || has(nm, "girardi") || has(nm, "schlamm") ||
            has(meta, "burst") || has(meta, "full auto") ||
            has(desc, "service") || has(desc, "tactical") || has(desc, "military")) {
            return "GRID_SML_L_WPN_PISTOL_SERVICE";
        }
        return "GRID_SML_L_WPN_PISTOL_CIVILIAN";
    }
    if (cat == "revolvers") {
        if (has(nm, "mustang") || has(nm, "akulus") || has(nm, "morgan") ||
            has(meta, "magnum") || has(meta, ".357") || has(meta, ".44")) {
            return "GRID_SML_L_WPN_REVOLVER_MAGNUM";
        }
        return "GRID_SML_L_WPN_REVOLVER_CIVILIAN";
    }
    if (cat == "smgs") {
        if (has(nm, "w-10") || has(nm, "type 9") ||
            has(desc, "micro") || has(desc, "machine pistol")) {
            return "GRID_SML_L_WPN_SMG_MICRO";
        }
        return "GRID_SML_L_WPN_SMG_COMPACT";
    }
    if (cat == "assault rifles") {
        if (has(nm, "heathen") || has(desc, "bullpup")) {
            return "GRID_SML_L_WPN_AUTORIFLE_BULLPUP";
        }
        if (has(nm, "556") || has(nm, "vf-g1") || has(desc, "carbine")) {
            return "GRID_SML_L_WPN_AUTORIFLE_CARBINE";
        }
        return "GRID_SML_L_WPN_AUTORIFLE_ASSAULT";
    }
    if (cat == "rifles") {
        if (has(nm, "w-22") || has(desc, "small game") || has(desc, "hunting")) {
            return "GRID_SML_L_WPN_SNIPER_HUNTER";
        }
        return "GRID_SML_L_WPN_SNIPER_SERVICE";
    }
    if (cat == "sniper rifles") {
        if (has(nm, "laird") || has(nm, "sm-69") ||
            has(desc, "hunting") || has(desc, "hunters")) {
            return "GRID_SML_L_WPN_SNIPER_HUNTER";
        }
        return "GRID_SML_L_WPN_SNIPER_SERVICE";
    }
    if (cat == "throwables") {
        if (has(nm, "flash")) return "GRID_SML_L_WPN_THROWN_FLASHBANG";
        if (has(nm, "molotov")) return "GRID_SML_L_WPN_THROWN_MOLOTOV";
        if (has(nm, "sticky") || has(nm, "bomb")) return "GRID_SML_L_WPN_THROWN_BOMB";
        if (has(nm, "frag") || has(nm, "grenade")) return "GRID_SML_L_WPN_THROWN_GRENADE";
        return "";
    }
    if (cat == "knives & blades") {
        if (has(nm, "machete")) return "GRID_SML_L_WPN_MELEE_MACHETE";
        return "GRID_SML_L_WPN_MELEE_KNIFE";
    }
    if (cat == "bats, clubs & tools") {
        if (has(nm, "bat") && !has(nm, "baton")) return "GRID_SML_L_WPN_MELEE_BAT";
        if (has(nm, "hammer") || has(nm, "mallet") || has(nm, "sledge")) return "GRID_SML_L_WPN_MELEE_HAMMER";
        if (has(nm, "knuckle")) return "GRID_SML_L_WPN_MELEE_KNUCKLE";
        if (has(nm, "pool cue")) return "GRID_SML_L_WPN_MELEE_POOLCUE";
        return "";
    }
    if (cat == "sports & toys") {
        if (has(nm, "golf club")) return "GRID_SML_L_WPN_MELEE_GOLFCLUB";
        return "";
    }
    if (cat == "story & npc versions") {
        if (has(nm, "pistol")) return "GRID_SML_L_WPN_PISTOL_SERVICE";
        if (has(nm, "assault rifle")) return "GRID_SML_L_WPN_AUTORIFLE_ASSAULT";
        return "";
    }
    // Shotguns, Machine Guns, Launchers, Special Guns, Gadgets, Hidden: no verified ttdb_ui.ttpf image yet.
    return "";
}

void PreviewCache::clear() {
    for (auto& kv : entries_) {
        if (kv.second.tex >= 0) releaseTexture(kv.second.tex);
    }
    entries_.clear();
    for (auto& kv : weaponTex_) {
        if (kv.second >= 0) releaseTexture(kv.second);
    }
    weaponTex_.clear();
}

void PreviewCache::evictIfNeeded() {
    size_t live = 0;
    for (const auto& kv : entries_) if (kv.second.tex >= 0) ++live;
    while (live > kMaxCached) {
        auto oldest = entries_.end();
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->second.tex < 0) continue;
            if (oldest == entries_.end() || it->second.lastUsed < oldest->second.lastUsed) {
                oldest = it;
            }
        }
        if (oldest == entries_.end()) break;
        releaseTexture(oldest->second.tex);
        oldest->second.tex = -1;
        oldest->second.nextRetry = 1e18;  // Don't instantly reload; evicted entry can re-open on explicit revisit if cleared
        entries_.erase(oldest);
        --live;
    }
}

int PreviewCache::queryTexture(const PreviewInfo& info, double now) {
    std::string texName;
    if (info.kind == PreviewKind::Weapon) {
        texName = weaponTextureName(info);
        if (texName.empty()) return -1;
        auto wit = weaponTex_.find(texName);
        if (wit != weaponTex_.end()) return wit->second;

        // Weapon textures in ttdb_ui.ttpf use BCPack BC1 (codec 0x04), unsupported by ViceHook 0.20.0.
        // Decode in-memory with Vicefart's built-in ttpf + BCPack BC1 decoder (port of bcpack-rs, MIT/Apache-2.0).
        if (!ttpfTried_) {
            ttpfTried_ = true;
            std::wstring path = findTtpfPath();
            std::string why;
            if (path.empty()) {
                logLine("[Vicefart] Weapon previews: ttdb_ui.ttpf not found.");
            } else if (!ttpf::open(path, &why)) {
                logLine(("[Vicefart] Weapon previews: could not open ttdb_ui.ttpf: " + why).c_str());
            } else {
                logLine("[Vicefart] Weapon previews: opened ttdb_ui.ttpf with built-in BCPack BC1 decoder.");
            }
        }
        if (ttpf::isOpen()) {
            uint64_t key = ttpf::name64(texName);
            ttpf::Picture pic;
            std::string why;
            if (ttpf::decode(key, &pic, 1, &why) && pic.width > 0 && pic.height > 0 && !pic.bgra.empty()) {
                int id = createTextureFromPixels(pic.bgra.data(), pic.width, pic.height);
                weaponTex_[texName] = id;
                if (id >= 0) {
                    char msg[160];
                    std::snprintf(msg, sizeof(msg), "[Vicefart] Decoded weapon preview %s (%dx%d) -> tex %d",
                                  texName.c_str(), pic.width, pic.height, id);
                    logLine(msg);
                }
                return id;
            }
            logLine(("[Vicefart] Weapon preview decode failed for " + texName + ": " + why).c_str());
            weaponTex_[texName] = -1;
            return -1;
        }
        weaponTex_[texName] = -1;
        return -1;
    }

    if (info.kind != PreviewKind::Vehicle || info.modelName.empty()) return -1;
    texName = vehicleTextureName(info.modelName);

    auto& e = entries_[texName];
    if (e.tex >= 0) {
        e.lastUsed = useClock_++;
        return e.tex;
    }
    if (e.tex == -1 && e.triedRaw) return -1;
    if (now < e.nextRetry) return (e.tex == -2) ? -2 : -1;

    uint64_t key = modelKey64(texName);
    char uri[96];
    if (!e.triedRaw) {
        std::snprintf(uri, sizeof(uri), "game-preview:v/%016llx", static_cast<unsigned long long>(key));
        int id = createTexture(uri);
        if (id >= 0) {
            e.tex = id;
            e.lastUsed = useClock_++;
            evictIfNeeded();
            return id;
        }
        if (id == -2) {
            e.tex = -2;
            e.nextRetry = now + 0.35;
            return -2;
        }
        e.triedRaw = true;
        std::snprintf(uri, sizeof(uri), "game-picture:%s", texName.c_str());
        int id2 = createTexture(uri);
        if (id2 >= 0) {
            e.tex = id2;
            e.lastUsed = useClock_++;
            evictIfNeeded();
            return id2;
        }
        if (id2 == -2) {
            e.tex = -2;
            e.triedRaw = false;
            e.nextRetry = now + 0.35;
            return -2;
        }
        e.tex = -1;
        return -1;
    }
    return -1;
}

void PreviewCache::drawSilhouette(const PreviewInfo& info, float cx, float cy, float w, float h,
                                  float alpha, const Theme& t) {
    const uint32_t bodyCol = ColorUtil::withAlpha(t.accent2, alpha * 0.24f);
    const uint32_t edgeCol = ColorUtil::withAlpha(t.accent2, alpha * 0.85f);
    const uint32_t hiCol = ColorUtil::withAlpha(t.textSelected, alpha * 0.50f);
    const uint32_t wheelCol = ColorUtil::withAlpha(t.panelBg, alpha * 0.92f);
    const float th = 0.0014f;

    // Subtle radial-ish glow bars behind silhouette
    drawRect(cx - w * 0.32f, cy - h * 0.18f, w * 0.64f, h * 0.36f, ColorUtil::withAlpha(t.accent, alpha * 0.07f));
    lineNorm(cx, cy, w, h, -0.78f, 0.55f, 0.78f, 0.55f, 0.0008f, ColorUtil::withAlpha(t.accent, alpha * 0.22f));

    if (info.kind == PreviewKind::Weapon) {
        std::string cat = toLowerCopy(info.category);
        if (containsCI(cat, "pistol") || containsCI(cat, "revolver")) {
            static const float p[] = {
                -0.42f,-0.24f,  0.48f,-0.24f,  0.48f,-0.04f,  0.04f,-0.04f,
                -0.06f, 0.12f, -0.18f, 0.44f, -0.38f, 0.40f, -0.26f, 0.02f,
                -0.42f,-0.04f
            };
            polyNorm(cx, cy, w, h, p, 9, bodyCol);
            lineNorm(cx, cy, w, h, -0.42f,-0.24f, 0.48f,-0.24f, th, edgeCol);
            lineNorm(cx, cy, w, h, 0.48f,-0.24f, 0.48f,-0.04f, th, edgeCol);
            lineNorm(cx, cy, w, h, 0.48f,-0.04f, -0.02f,-0.04f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.06f,0.12f, -0.18f,0.44f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.18f,0.44f, -0.38f,0.40f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.38f,0.40f, -0.26f,0.02f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.42f,-0.24f, -0.42f,-0.04f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.32f,-0.16f, 0.36f,-0.16f, 0.0009f, hiCol);
        } else if (containsCI(cat, "sniper")) {
            static const float p[] = {
                -0.78f,-0.04f, -0.46f,-0.14f,  0.14f,-0.14f,  0.80f,-0.12f,
                 0.80f,-0.04f,  0.16f,-0.02f,  0.02f, 0.14f, -0.10f, 0.12f,
                -0.12f, 0.30f, -0.24f, 0.30f, -0.28f, 0.06f, -0.78f, 0.16f
            };
            polyNorm(cx, cy, w, h, p, 12, bodyCol);
            static const float sc[] = { -0.22f,-0.32f, 0.24f,-0.32f, 0.24f,-0.20f, -0.22f,-0.20f };
            polyNorm(cx, cy, w, h, sc, 4, ColorUtil::withAlpha(t.accent, alpha * 0.40f));
            lineNorm(cx, cy, w, h, -0.78f,-0.04f, 0.80f,-0.12f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.22f,-0.32f, 0.24f,-0.32f, th, hiCol);
            lineNorm(cx, cy, w, h, 0.38f,-0.02f, 0.46f,0.34f, th, edgeCol);
        } else if (containsCI(cat, "shotgun")) {
            static const float p[] = {
                -0.78f, 0.04f, -0.40f,-0.14f,  0.76f,-0.14f,  0.76f,-0.02f,
                 0.30f,-0.02f,  0.28f, 0.08f, -0.18f, 0.08f, -0.34f, 0.24f,
                -0.78f, 0.28f
            };
            polyNorm(cx, cy, w, h, p, 9, bodyCol);
            lineNorm(cx, cy, w, h, -0.78f,0.04f, 0.76f,-0.14f, th, edgeCol);
            lineNorm(cx, cy, w, h, 0.76f,-0.14f, 0.76f,-0.02f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.78f,0.28f, -0.34f,0.24f, th, edgeCol);
            lineNorm(cx, cy, w, h, 0.02f,0.05f, 0.40f,0.05f, 0.0018f, hiCol);
        } else if (containsCI(cat, "launcher")) {
            static const float p[] = {
                -0.72f,-0.16f,  0.72f,-0.16f,  0.76f, 0.06f, -0.72f, 0.06f
            };
            polyNorm(cx, cy, w, h, p, 4, bodyCol);
            lineNorm(cx, cy, w, h, -0.72f,-0.16f, 0.72f,-0.16f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.72f, 0.06f, 0.76f, 0.06f, th, edgeCol);
            static const float tip[] = { 0.68f,-0.22f, 0.88f,-0.05f, 0.68f,0.12f };
            polyNorm(cx, cy, w, h, tip, 3, ColorUtil::withAlpha(t.warn, alpha * 0.65f));
            lineNorm(cx, cy, w, h, -0.10f,0.06f, -0.18f,0.38f, th, edgeCol);
            lineNorm(cx, cy, w, h, 0.22f,0.06f, 0.22f,0.34f, th, edgeCol);
        } else if (containsCI(cat, "knife") || containsCI(cat, "blade")) {
            static const float p[] = { -0.58f,0.34f, -0.12f,-0.08f, 0.60f,-0.34f, 0.22f,0.12f, -0.44f,0.42f };
            polyNorm(cx, cy, w, h, p, 5, bodyCol);
            lineNorm(cx, cy, w, h, -0.12f,-0.08f, 0.60f,-0.34f, th, hiCol);
            lineNorm(cx, cy, w, h, 0.60f,-0.34f, 0.22f,0.12f, th, edgeCol);
        } else {
            // Assault rifle / SMG / MG silhouette
            static const float p[] = {
                -0.74f,-0.02f, -0.42f,-0.16f,  0.24f,-0.16f,  0.26f,-0.24f,
                 0.32f,-0.16f,  0.74f,-0.12f,  0.74f,-0.02f,  0.34f, 0.02f,
                 0.22f, 0.06f,  0.14f, 0.42f, -0.02f, 0.40f,  0.02f, 0.08f,
                -0.20f, 0.08f, -0.32f, 0.34f, -0.46f, 0.32f, -0.38f, 0.06f,
                -0.74f, 0.18f
            };
            polyNorm(cx, cy, w, h, p, 17, bodyCol);
            lineNorm(cx, cy, w, h, -0.74f,-0.02f, -0.42f,-0.16f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.42f,-0.16f, 0.74f,-0.12f, th, edgeCol);
            lineNorm(cx, cy, w, h, 0.74f,-0.12f, 0.74f,-0.02f, th, edgeCol);
            lineNorm(cx, cy, w, h, 0.22f,0.06f, 0.14f,0.42f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.32f,0.34f, -0.46f,0.32f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.22f,-0.10f, 0.18f,-0.10f, 0.0009f, hiCol);
        }
        return;
    }

    if (info.kind == PreviewKind::Vehicle) {
        std::string cat = toLowerCopy(info.category);
        if (containsCI(cat, "heli")) {
            static const float p[] = {
                -0.68f,-0.08f, -0.18f,-0.14f, 0.08f,-0.24f, 0.44f,-0.12f,
                 0.54f, 0.12f,  0.18f, 0.22f, -0.18f,0.16f, -0.68f,-0.02f
            };
            polyNorm(cx, cy, w, h, p, 8, bodyCol);
            lineNorm(cx, cy, w, h, -0.68f,-0.34f, 0.68f,-0.34f, 0.0018f, hiCol);
            lineNorm(cx, cy, w, h, 0.04f,-0.34f, 0.04f,-0.20f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.74f,-0.22f, -0.74f,0.10f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.20f,0.34f, 0.46f,0.34f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.02f,0.20f, -0.02f,0.34f, th, edgeCol);
            lineNorm(cx, cy, w, h, 0.30f,0.20f, 0.30f,0.34f, th, edgeCol);
        } else if (containsCI(cat, "plane") || containsCI(cat, "aircraft")) {
            static const float p[] = {
                -0.72f,-0.02f, -0.60f,-0.34f, -0.44f,-0.08f,  0.02f,-0.10f,
                 0.24f,-0.36f,  0.34f,-0.08f,  0.76f, 0.00f,  0.64f, 0.12f,
                -0.72f, 0.10f
            };
            polyNorm(cx, cy, w, h, p, 9, bodyCol);
            lineNorm(cx, cy, w, h, -0.72f,-0.02f, 0.76f,0.00f, th, edgeCol);
            lineNorm(cx, cy, w, h, 0.02f,-0.10f, 0.24f,-0.36f, th, hiCol);
        } else if (containsCI(cat, "boat") || containsCI(cat, "sea")) {
            static const float p[] = {
                -0.70f, 0.04f, -0.18f, 0.04f, 0.04f,-0.22f, 0.28f,-0.06f,
                 0.74f, 0.02f,  0.54f, 0.28f, -0.62f, 0.28f
            };
            polyNorm(cx, cy, w, h, p, 7, bodyCol);
            lineNorm(cx, cy, w, h, -0.74f,0.34f, 0.74f,0.34f, th, ColorUtil::withAlpha(t.accent2, alpha * 0.55f));
            lineNorm(cx, cy, w, h, -0.70f,0.04f, 0.74f,0.02f, th, edgeCol);
        } else if (containsCI(cat, "bike") || containsCI(cat, "motor") || containsCI(cat, "cycle")) {
            lineNorm(cx, cy, w, h, -0.44f,0.22f, -0.10f,-0.08f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.10f,-0.08f, 0.26f,-0.12f, th, edgeCol);
            lineNorm(cx, cy, w, h, 0.26f,-0.12f, 0.44f,0.22f, th, edgeCol);
            lineNorm(cx, cy, w, h, 0.16f,-0.26f, 0.34f,-0.22f, th, hiCol);
            float rw = w * 0.11f, rh = rw * game::windowAspect();
            drawRoundedBorder(cx - w * 0.22f - rw * 0.5f, cy + h * 0.11f - rh * 0.5f, rw, rh, th, edgeCol);
            drawRoundedBorder(cx + w * 0.22f - rw * 0.5f, cy + h * 0.11f - rh * 0.5f, rw, rh, th, edgeCol);
        } else {
            // Sleek sports car silhouette
            static const float p[] = {
                -0.74f, 0.26f, -0.70f,-0.02f, -0.34f,-0.08f, -0.10f,-0.32f,
                 0.28f,-0.32f,  0.48f,-0.06f,  0.76f, 0.04f,  0.76f, 0.26f
            };
            polyNorm(cx, cy, w, h, p, 8, bodyCol);
            lineNorm(cx, cy, w, h, -0.70f,-0.02f, -0.34f,-0.08f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.34f,-0.08f, -0.10f,-0.32f, th, hiCol);
            lineNorm(cx, cy, w, h, -0.10f,-0.32f, 0.28f,-0.32f, th, hiCol);
            lineNorm(cx, cy, w, h, 0.28f,-0.32f, 0.48f,-0.06f, th, hiCol);
            lineNorm(cx, cy, w, h, 0.48f,-0.06f, 0.76f,0.04f, th, edgeCol);
            lineNorm(cx, cy, w, h, -0.74f,0.26f, 0.76f,0.26f, th, edgeCol);
            float rw = w * 0.11f, rh = rw * game::windowAspect();
            drawRect(cx - w * 0.22f - rw * 0.5f, cy + h * 0.13f - rh * 0.5f, rw, rh, wheelCol);
            drawRoundedBorder(cx - w * 0.22f - rw * 0.5f, cy + h * 0.13f - rh * 0.5f, rw, rh, th, edgeCol);
            drawRect(cx + w * 0.22f - rw * 0.5f, cy + h * 0.13f - rh * 0.5f, rw, rh, wheelCol);
            drawRoundedBorder(cx + w * 0.22f - rw * 0.5f, cy + h * 0.13f - rh * 0.5f, rw, rh, th, edgeCol);
        }
        return;
    }

    if (info.kind == PreviewKind::Ped) {
        float hw = w * 0.11f, hh = hw * game::windowAspect();
        drawRect(cx - hw * 0.5f, cy - hh * 1.15f, hw, hh, bodyCol);
        drawRoundedBorder(cx - hw * 0.5f, cy - hh * 1.15f, hw, hh, th, edgeCol);
        static const float tso[] = { -0.22f,-0.16f, 0.22f,-0.16f, 0.26f,0.34f, -0.26f,0.34f };
        polyNorm(cx, cy, w, h, tso, 4, bodyCol);
        lineNorm(cx, cy, w, h, -0.22f,-0.16f, 0.22f,-0.16f, th, hiCol);
        return;
    }

    // Object / Item / Wardrobe crisp hex badge
    static const float hex[] = { 0.0f,-0.46f, 0.28f,-0.22f, 0.28f,0.22f, 0.0f,0.46f, -0.28f,0.22f, -0.28f,-0.22f };
    polyNorm(cx, cy, w, h, hex, 6, bodyCol);
    lineNorm(cx, cy, w, h, 0.0f,-0.46f, 0.28f,-0.22f, th, edgeCol);
    lineNorm(cx, cy, w, h, 0.28f,-0.22f, 0.28f,0.22f, th, edgeCol);
    lineNorm(cx, cy, w, h, 0.28f,0.22f, 0.0f,0.46f, th, edgeCol);
    lineNorm(cx, cy, w, h, 0.0f,0.46f, -0.28f,0.22f, th, edgeCol);
    lineNorm(cx, cy, w, h, -0.28f,0.22f, -0.28f,-0.22f, th, edgeCol);
    lineNorm(cx, cy, w, h, -0.28f,-0.22f, 0.0f,-0.46f, th, edgeCol);
    const char* code = (info.kind == PreviewKind::Object) ? "PROP"
                     : (info.kind == PreviewKind::Item) ? "ITEM"
                     : (info.kind == PreviewKind::Wardrobe) ? "FIT" : "MOD";
    drawTextFont(code, cx, cy - h * 0.09f, h * 0.16f, hiCol, 1, 2);
}

void PreviewCache::drawCard(const PreviewInfo& info, float x, float y, float w, float h,
                            float alpha, float scale, double now, const Theme& t) {
    // Only Vehicles and Weapons display preview cards.
    if ((info.kind != PreviewKind::Vehicle && info.kind != PreviewKind::Weapon) ||
        alpha <= 0.02f || w < 0.05f || h < 0.05f) {
        return;
    }

    const float pad = 0.0085f * scale;
    const float rOuter = draw::pxToNormY(12.0f, scale);
    const float rStage = draw::pxToNormY(8.0f, scale);
    // Outer ambient shadow & rounded glass panel
    draw::fillRoundRect(x - 0.002f, y + 0.004f, w + 0.004f, h + 0.003f, rOuter, ColorUtil::withAlpha(0x00000072u, alpha), 4);
    draw::fillRoundRect(x, y, w, h, rOuter, ColorUtil::withAlpha(t.panelBg, alpha * 0.94f), 4);
    draw::strokeRoundRect(x, y, w, h, rOuter, 0.0010f, ColorUtil::withAlpha(0xFFFFFF22u, alpha), 4);

    // Kind label
    const char* kindTxt = (info.kind == PreviewKind::Vehicle) ? "VEHICLE PREVIEW" : "WEAPON PREVIEW";
    drawTextFont(kindTxt, x + pad, y + pad * 0.75f, 0.0095f * scale,
                 ColorUtil::withAlpha(t.accent2, alpha * 0.95f), 0, 2);
    if (!info.category.empty()) {
        drawTextFont(info.category.c_str(), x + w - pad, y + pad * 0.75f, 0.0090f * scale,
                     ColorUtil::withAlpha(t.textMuted, alpha * 0.95f), 2, 2);
    }

    // Image stage
    float imgX = x + pad;
    float imgY = y + 0.025f * scale;
    float imgW = w - pad * 2.0f;
    float aspect = game::windowAspect();
    // 2:1 studio card ratio in screen coordinates
    float imgH = std::min(imgW * aspect * 0.50f, h * 0.50f);

    draw::fillRoundRect(imgX, imgY, imgW, imgH, rStage, ColorUtil::withAlpha(0x050A14EEu, alpha), 4);
    draw::strokeRoundRect(imgX, imgY, imgW, imgH, rStage, 0.0009f, ColorUtil::withAlpha(t.accent, alpha * 0.28f), 4);

    int tex = queryTexture(info, now);
    if (tex >= 0) {
        float boxPad = 0.004f * scale;
        float bx = imgX + boxPad;
        float by = imgY + boxPad;
        float bw = std::max(0.01f, imgW - boxPad * 2.0f);
        float bh = std::max(0.01f, imgH - boxPad * 2.0f);
        int tw = 0, th = 0;
        if (getImageInfo(tex, &tw, &th, nullptr, nullptr) && tw > 0 && th > 0) {
            // Fit inside stage preserving native image aspect ratio in physical screen pixels.
            float imgAsp = float(tw) / float(th);
            float boxAsp = (bw * aspect) / bh;
            float dw = bw, dh = bh;
            if (imgAsp > boxAsp) {
                dh = (bw * aspect) / imgAsp;
            } else {
                dw = (bh * imgAsp) / aspect;
            }
            bx += (bw - dw) * 0.5f;
            by += (bh - dh) * 0.5f;
            bw = dw;
            bh = dh;
        }
        drawImage(tex, bx, by, bw, bh, alpha);
    } else {
        drawSilhouette(info, imgX + imgW * 0.5f, imgY + imgH * 0.5f, imgW * 0.86f, imgH * 0.84f, alpha, t);
        if (tex == -2) {
            float pulse = 0.45f + 0.45f * std::sin(float(now * 5.0));
            drawTextFont("LOADING STUDIO IMAGE...", imgX + imgW * 0.5f, imgY + imgH - 0.017f * scale,
                         0.0085f * scale, ColorUtil::withAlpha(t.accent2, alpha * pulse), 1, 2);
        } else if (info.kind == PreviewKind::Vehicle) {
            drawTextFont("NO GAME IMAGE", imgX + imgW * 0.5f, imgY + imgH - 0.016f * scale,
                         0.0082f * scale, ColorUtil::withAlpha(t.textMuted, alpha * 0.72f), 1, 2);
        } else if (info.kind == PreviewKind::Weapon) {
            drawTextFont("CLASS SILHOUETTE", imgX + imgW * 0.5f, imgY + imgH - 0.016f * scale,
                         0.0082f * scale, ColorUtil::withAlpha(t.textMuted, alpha * 0.72f), 1, 2);
        }
    }

    // Details below image stage
    float curY = imgY + imgH + pad * 1.15f;
    drawTextFont(info.title.c_str(), imgX, curY, 0.0148f * scale,
                 ColorUtil::withAlpha(t.textSelected, alpha), 0, 2);
    curY += 0.021f * scale;

    // Code + Hash chips
    float chipX = imgX;
    if (!info.modelName.empty()) {
        drawTagChip(info.modelName.c_str(), chipX, curY, 0.0165f * scale, 0.0085f * scale,
                    ColorUtil::withAlpha(t.accent, alpha * 0.16f),
                    ColorUtil::withAlpha(t.accent, alpha * 0.42f),
                    ColorUtil::withAlpha(t.accent2, alpha));
        chipX += getTextWidthFont(info.modelName.c_str(), 0.0085f * scale, 2) + 0.013f;
    }
    if (info.hash != 0 && curY + 0.020f * scale < y + h - 0.026f * scale) {
        char hb[28];
        if (info.hash > 0xFFFFFFFFull) {
            std::snprintf(hb, sizeof(hb), "0x%016llX", static_cast<unsigned long long>(info.hash));
        } else {
            std::snprintf(hb, sizeof(hb), "0x%08X", static_cast<unsigned int>(info.hash));
        }
        if (chipX + getTextWidthFont(hb, 0.0082f * scale, 2) + 0.010f < x + w - pad) {
            drawTagChip(hb, chipX, curY, 0.0165f * scale, 0.0082f * scale,
                        ColorUtil::withAlpha(0xFFFFFF14u, alpha),
                        ColorUtil::withAlpha(0xFFFFFF22u, alpha),
                        ColorUtil::withAlpha(t.textDim, alpha));
        }
    }
    curY += 0.022f * scale;

    if (!info.meta.empty() && curY + 0.016f * scale < y + h - 0.024f * scale) {
        drawWrappedSimple(info.meta, imgX, curY, imgW, 0.0098f * scale, 0.0135f * scale,
                          ColorUtil::withAlpha(t.accent2, alpha * 0.88f), 2);
        curY += 0.020f * scale;
    }
    if (!info.desc.empty() && curY + 0.016f * scale < y + h - 0.024f * scale) {
        int maxL = std::max(1, int((y + h - 0.028f * scale - curY) / (0.0135f * scale)));
        drawWrappedSimple(info.desc, imgX, curY, imgW, 0.0098f * scale, 0.0135f * scale,
                          ColorUtil::withAlpha(t.textDim, alpha * 0.90f), std::min(maxL, 4));
    }

    // Bottom quick hint pill
    float hintH = 0.021f * scale;
    float hintY = y + h - hintH - pad * 0.8f;
    if (hintY > imgY + imgH + 0.010f) {
        draw::fillRoundRect(imgX, hintY, imgW, hintH, hintH * 0.35f, ColorUtil::withAlpha(t.accent, alpha * 0.16f), 3);
        draw::strokeRoundRect(imgX, hintY, imgW, hintH, hintH * 0.35f, 0.0008f, ColorUtil::withAlpha(t.accent, alpha * 0.40f), 3);
        const char* act = (info.kind == PreviewKind::Weapon || info.kind == PreviewKind::Item) ? "ENTER / CLICK TO GIVE"
                        : (info.kind == PreviewKind::Wardrobe) ? "ENTER / CLICK TO WEAR"
                        : "ENTER / CLICK TO SPAWN";
        drawTextFont(act, imgX + imgW * 0.5f, hintY + (hintH - 0.0090f * scale) * 0.42f,
                     0.0090f * scale, ColorUtil::withAlpha(t.accent2, alpha), 1, 2);
    }
}

}  // namespace vf
