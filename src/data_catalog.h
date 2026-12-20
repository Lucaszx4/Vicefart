#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace vf {

struct ModelEntry {
    std::string category;
    std::string name;
    std::string display;
    uint64_t key = 0;
};

struct WeaponEntry {
    std::string category;
    std::string name;
    std::string desc;
    std::string meta;
    uint32_t hash = 0;
};

struct LocationEntry {
    std::string name;
    std::string region;
    std::string category;
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

class DataCatalog {
public:
    void loadAll(const std::string& vicefartDataDir, const std::string& modsDir,
                 const std::string& savedPlacesPath);

    bool savePlace(const std::string& name, float x, float y, float z);
    bool deletePlace(size_t index);

    const std::vector<ModelEntry>& vehicles() const { return vehicles_; }
    const std::vector<ModelEntry>& peds() const { return peds_; }
    const std::vector<ModelEntry>& objects() const { return objects_; }
    const std::vector<WeaponEntry>& weapons() const { return weapons_; }
    const std::vector<LocationEntry>& locations() const { return locations_; }
    const std::vector<LocationEntry>& savedPlaces() const { return savedPlaces_; }

    std::vector<std::string> categoriesOf(const std::vector<ModelEntry>& list) const;
    std::vector<std::string> weaponCategories() const;
    std::vector<std::string> locationRegions() const;

private:
    std::string findFile(const std::string& primaryDir, const std::string& modsDir,
                         const std::string& fileName) const;
    void loadModelsFile(const std::string& path, std::vector<ModelEntry>& out);
    void loadWeaponsFile(const std::string& path);
    void loadLocationsFile(const std::string& path);
    void loadSavedPlaces();
    void writeSavedPlaces() const;
    void addFallbackEntries();

    std::string savedPlacesPath_;
    std::vector<ModelEntry> vehicles_;
    std::vector<ModelEntry> peds_;
    std::vector<ModelEntry> objects_;
    std::vector<WeaponEntry> weapons_;
    std::vector<LocationEntry> locations_;
    std::vector<LocationEntry> savedPlaces_;
};

}  // namespace vf
