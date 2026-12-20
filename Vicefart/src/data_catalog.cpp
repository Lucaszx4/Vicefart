#include "data_catalog.h"
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>
#include "murmur3.h"
#include "weapons_catalog.inc"

namespace vf {

namespace {

std::string trim(std::string s) {
    auto ok = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), ok));
    s.erase(std::find_if(s.rbegin(), s.rend(), ok).base(), s.end());
    return s;
}

std::vector<std::string> split(const std::string& s, char delim) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t pos = s.find(delim, start);
        if (pos == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

bool fileExists(const std::string& path) {
    DWORD attr = GetFileAttributesA(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

std::string prettyName(std::string s) {
    for (char& c : s) {
        if (c == '_') c = ' ';
    }
    bool cap = true;
    for (char& c : s) {
        if (c == ' ') cap = true;
        else if (cap) {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            cap = false;
        }
    }
    return s;
}

}  // namespace

std::string DataCatalog::findFile(const std::string& primaryDir, const std::string& modsDir,
                                  const std::string& fileName) const {
    std::string p1 = primaryDir + "\\" + fileName;
    if (fileExists(p1)) return p1;
    // Reuse Kerosene's plain-text community catalogs if present side-by-side
    std::string p2 = modsDir + "\\Kerosene\\" + fileName;
    if (fileExists(p2)) return p2;
    return "";
}

void DataCatalog::loadModelsFile(const std::string& path, std::vector<ModelEntry>& out) {
    if (path.empty()) return;
    std::ifstream in(path);
    if (!in) return;

    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        auto cols = split(line, '|');
        if (cols.size() < 2) continue;

        ModelEntry e;
        e.category = trim(cols[0]);
        e.name = trim(cols[1]);
        if (e.name.empty()) continue;
        e.display = prettyName(e.name);

        if (cols.size() >= 3) {
            std::string c2 = trim(cols[2]);
            if (c2.rfind("0x", 0) == 0 || c2.rfind("0X", 0) == 0) {
                e.key = parseHex64(c2);
            }
        }
        if (cols.size() >= 4) {
            std::string c3 = trim(cols[3]);
            if (c3.rfind("title=", 0) == 0 && c3.size() > 6) {
                e.display = c3.substr(6);
            }
        }
        if (e.key == 0) e.key = modelKey64(e.name);
        if (e.category.empty()) e.category = "Misc";
        out.push_back(std::move(e));
    }
}

void DataCatalog::loadWeaponsFile(const std::string& path) {
    weapons_.clear();
    // Primary source: MIT-licensed Kerosene GTA VI 1.0.2.1 weapon catalog (130 weapons)
    constexpr int kNumCats = int(sizeof(kCatNames) / sizeof(kCatNames[0]));
    for (const CatWeapon& c : kCatalog) {
        if (c.hash == 0x5595784Fu) continue;  // Unarmed
        WeaponEntry w;
        w.hash = c.hash;
        w.category = (c.cat < kNumCats) ? kCatNames[c.cat] : "Weapons";
        w.name = c.name ? c.name : "Weapon";
        std::string info;
        if (c.maker && c.maker[0]) info += c.maker;
        if (c.caliber && c.caliber[0]) info += (info.empty() ? "" : " • ") + std::string(c.caliber);
        if (c.fire && c.fire[0]) info += (info.empty() ? "" : " • ") + std::string(c.fire);
        w.meta = info;
        w.desc = (c.desc && c.desc[0]) ? c.desc : (w.meta.empty() ? w.category : w.meta);
        weapons_.push_back(std::move(w));
    }
    if (!weapons_.empty() || path.empty()) return;

    std::ifstream in(path);
    if (!in) return;

    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        if (line.rfind("variant|", 0) == 0) continue;
        auto cols = split(line, '|');
        if (cols.size() < 3) continue;
        std::string h = trim(cols[0]);
        if (h.rfind("0x", 0) != 0 && h.rfind("0X", 0) != 0) continue;

        WeaponEntry w;
        w.hash = parseHex32(h);
        w.name = trim(cols[1]);
        w.category = trim(cols[2]);
        if (w.category.empty()) w.category = "Weapons";
        if (w.hash != 0 && !w.name.empty()) {
            weapons_.push_back(std::move(w));
        }
    }
}

void DataCatalog::loadLocationsFile(const std::string& path) {
    if (path.empty()) return;
    std::ifstream in(path);
    if (!in) return;

    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        auto cols = split(line, '|');
        if (cols.size() < 9) continue;
        try {
            LocationEntry l;
            l.x = std::stof(trim(cols[1]));
            l.y = std::stof(trim(cols[2]));
            l.z = std::stof(trim(cols[3]));
            l.region = trim(cols[4]);
            l.category = trim(cols[6]);
            l.name = trim(cols[8]);
            if (l.region.empty()) l.region = "Other";
            if (!l.name.empty()) locations_.push_back(std::move(l));
        } catch (...) {
        }
    }
}

void DataCatalog::loadSavedPlaces() {
    savedPlaces_.clear();
    std::ifstream in(savedPlacesPath_);
    if (!in) return;

    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        auto cols = split(line, '|');
        if (cols.size() < 4) continue;
        try {
            LocationEntry l;
            l.name = trim(cols[0]);
            l.x = std::stof(trim(cols[1]));
            l.y = std::stof(trim(cols[2]));
            l.z = std::stof(trim(cols[3]));
            l.region = "Saved";
            l.category = "Custom";
            savedPlaces_.push_back(std::move(l));
        } catch (...) {
        }
    }
}

void DataCatalog::writeSavedPlaces() const {
    std::ofstream out(savedPlacesPath_, std::ios::trunc);
    if (!out) return;
    out << "# Vicefart saved locations: name|x|y|z\n";
    for (const auto& l : savedPlaces_) {
        out << l.name << "|" << l.x << "|" << l.y << "|" << l.z << "\n";
    }
}

bool DataCatalog::savePlace(const std::string& name, float x, float y, float z) {
    LocationEntry l;
    l.name = name;
    l.x = x; l.y = y; l.z = z;
    l.region = "Saved";
    l.category = "Custom";
    savedPlaces_.push_back(std::move(l));
    writeSavedPlaces();
    return true;
}

bool DataCatalog::deletePlace(size_t index) {
    if (index >= savedPlaces_.size()) return false;
    savedPlaces_.erase(savedPlaces_.begin() + static_cast<std::ptrdiff_t>(index));
    writeSavedPlaces();
    return true;
}

void DataCatalog::addFallbackEntries() {
    if (vehicles_.empty()) {
        vehicles_.push_back({"Super", "emerus", "Emerus", modelKey64("emerus")});
        vehicles_.push_back({"Sports", "banshee", "Banshee", modelKey64("banshee")});
    }
    if (peds_.empty()) {
        peds_.push_back({"Story", "player_story000_00", "Player Story 000", 0x6B13B6B43F959856ULL});
    }
    if (weapons_.empty()) {
        weapons_.push_back({"Pistols", "Duke 1922", "Service pistol", ".45 Cal", 0x63701876u});
    }
    if (objects_.empty()) {
        objects_.push_back({"Props", "prop_am_gurney_01a", "Hospital Gurney", 0x69A90EE1885248A2ULL});
    }
}

void DataCatalog::loadAll(const std::string& vicefartDataDir, const std::string& modsDir,
                          const std::string& savedPlacesPath) {
    savedPlacesPath_ = savedPlacesPath;
    vehicles_.clear();
    peds_.clear();
    objects_.clear();
    weapons_.clear();
    locations_.clear();

    loadModelsFile(findFile(vicefartDataDir, modsDir, "vehicles.txt"), vehicles_);
    loadModelsFile(findFile(vicefartDataDir, modsDir, "peds.txt"), peds_);
    loadModelsFile(findFile(vicefartDataDir, modsDir, "objects.txt"), objects_);
    loadWeaponsFile(findFile(vicefartDataDir, modsDir, "weapons.txt"));
    loadLocationsFile(findFile(vicefartDataDir, modsDir, "locations.txt"));
    loadSavedPlaces();
    addFallbackEntries();
}

std::vector<std::string> DataCatalog::categoriesOf(const std::vector<ModelEntry>& list) const {
    std::set<std::string> seen;
    std::vector<std::string> out;
    for (const auto& e : list) {
        if (seen.insert(e.category).second) out.push_back(e.category);
    }
    return out;
}

std::vector<std::string> DataCatalog::weaponCategories() const {
    std::set<std::string> seen;
    std::vector<std::string> out;
    for (const auto& w : weapons_) {
        if (seen.insert(w.category).second) out.push_back(w.category);
    }
    return out;
}

std::vector<std::string> DataCatalog::locationRegions() const {
    std::set<std::string> seen;
    std::vector<std::string> out;
    for (const auto& l : locations_) {
        if (seen.insert(l.region).second) out.push_back(l.region);
    }
    return out;
}

}  // namespace vf
