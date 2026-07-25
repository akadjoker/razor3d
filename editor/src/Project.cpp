#include "Project.hpp"
#include <json.hpp>
#include <fstream>
#include <filesystem>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
json SettingsToJson(const ProjectSettings& s)
{
    json j;
    j["sky_enabled"] = s.sky_enabled;
    j["time_of_day"] = s.time_of_day;
    j["ambient_color"] = {s.ambient_color.x, s.ambient_color.y, s.ambient_color.z};
    j["shadows_active"] = s.shadows_active;
    j["shadow_normal_bias"] = s.shadow_normal_bias;
    j["shadow_cascades"] = s.shadow_cascades;
    j["shadow_resolution"] = s.shadow_resolution;
    j["shadow_distance"] = s.shadow_distance;
    j["ssao_enabled"] = s.ssao_enabled;
    j["ssao_radius"] = s.ssao_radius;
    j["ssao_strength"] = s.ssao_strength;
    j["bloom_enabled"] = s.bloom_enabled;
    j["bloom_threshold"] = s.bloom_threshold;
    j["bloom_intensity"] = s.bloom_intensity;
    j["godrays_enabled"] = s.godrays_enabled;
    return j;
}

void SettingsFromJson(const json& j, ProjectSettings& s)
{
    s.sky_enabled = j.value("sky_enabled", s.sky_enabled);
    s.time_of_day = j.value("time_of_day", s.time_of_day);
    s.shadows_active = j.value("shadows_active", s.shadows_active);
    s.shadow_normal_bias = j.value("shadow_normal_bias", s.shadow_normal_bias);
    s.shadow_cascades = j.value("shadow_cascades", s.shadow_cascades);
    s.shadow_resolution = j.value("shadow_resolution", s.shadow_resolution);
    s.shadow_distance = j.value("shadow_distance", s.shadow_distance);
    s.ssao_enabled = j.value("ssao_enabled", s.ssao_enabled);
    s.ssao_radius = j.value("ssao_radius", s.ssao_radius);
    s.ssao_strength = j.value("ssao_strength", s.ssao_strength);
    s.bloom_enabled = j.value("bloom_enabled", s.bloom_enabled);
    s.bloom_threshold = j.value("bloom_threshold", s.bloom_threshold);
    s.bloom_intensity = j.value("bloom_intensity", s.bloom_intensity);
    s.godrays_enabled = j.value("godrays_enabled", s.godrays_enabled);
    if (j.contains("ambient_color") && j["ambient_color"].is_array() && j["ambient_color"].size() == 3)
        s.ambient_color = Vec3(j["ambient_color"][0].get<float>(), j["ambient_color"][1].get<float>(),
                               j["ambient_color"][2].get<float>());
}
} // namespace

std::string Project::scene_path(const SceneEntry& entry) const
{
    return (fs::path(m_rootDir) / "scenes" / entry.relativePath).string();
}

std::string Project::assets_path() const
{
    return (fs::path(m_rootDir) / m_assetsDir).string();
}

std::string Project::active_scene_path() const
{
    if (m_activeIndex < 0 || m_activeIndex >= (int)m_scenes.size()) return std::string();
    return scene_path(m_scenes[(size_t)m_activeIndex]);
}

std::string Project::asset_path(const AssetEntry& entry) const
{
    return (fs::path(m_rootDir) / m_assetsDir / entry.relativePath).string();
}

std::string Project::AddAsset(const std::string& fileName)
{
    std::string stem = fs::path(fileName).stem().string();
    std::string ext = fs::path(fileName).extension().string();
    std::string name = stem;
    std::string relPath = stem + ext;
    int suffix = 1;
    bool collision;
    do
    {
        collision = false;
        for (const AssetEntry& e : m_assets)
            if (e.name == name)
            {
                collision = true;
                break;
            }
        if (collision)
        {
            name = stem + std::to_string(++suffix);
            relPath = name + ext;
        }
    } while (collision);

    m_assets.push_back({name, relPath});
    return name;
}

std::string Project::AddScene(const std::string& name)
{
    std::string fileName = name + ".scene.json";
    int suffix = 1;
    bool collision;
    do
    {
        collision = false;
        for (const SceneEntry& e : m_scenes)
            if (e.relativePath == fileName)
            {
                collision = true;
                break;
            }
        if (collision) fileName = name + std::to_string(++suffix) + ".scene.json";
    } while (collision);

    SceneEntry entry;
    entry.name = name;
    entry.relativePath = fileName;
    m_scenes.push_back(entry);
    m_activeIndex = (int)m_scenes.size() - 1;
    return scene_path(entry);
}

bool Project::Save() const
{
    json j;
    j["name"] = m_name;
    j["active_index"] = m_activeIndex;
    j["assets_dir"] = m_assetsDir;
    j["settings"] = SettingsToJson(m_settings);
    j["scenes"] = json::array();
    for (const SceneEntry& e : m_scenes)
        j["scenes"].push_back({{"name", e.name}, {"path", e.relativePath}});
    j["assets"] = json::array();
    for (const AssetEntry& e : m_assets)
    {
        json aj = {{"name", e.name}, {"path", e.relativePath}};
        if (!e.targetMeshAsset.empty()) aj["target_mesh"] = e.targetMeshAsset;
        j["assets"].push_back(aj);
    }

    std::ofstream f(fs::path(m_rootDir) / "project.json");
    if (!f.is_open()) return false;
    f << j.dump(4);
    return true;
}

bool Project::Load(const std::string& rootDir)
{
    std::ifstream f(fs::path(rootDir) / "project.json");
    if (!f.is_open()) return false;

    json j;
    try
    {
        f >> j;
    }
    catch (const json::parse_error&)
    {
        return false;
    }

    m_rootDir = rootDir;
    m_name = j.value("name", std::string("Project"));
    m_activeIndex = j.value("active_index", -1);
    m_assetsDir = j.value("assets_dir", std::string("assets"));
    m_settings = ProjectSettings();
    if (j.contains("settings")) SettingsFromJson(j["settings"], m_settings);
    m_scenes.clear();
    if (j.contains("scenes") && j["scenes"].is_array())
        for (const json& sj : j["scenes"])
        {
            SceneEntry entry;
            entry.name = sj.value("name", std::string("Scene"));
            entry.relativePath = sj.value("path", std::string());
            if (!entry.relativePath.empty()) m_scenes.push_back(entry);
        }
    m_assets.clear();
    if (j.contains("assets") && j["assets"].is_array())
        for (const json& aj : j["assets"])
        {
            AssetEntry entry;
            entry.name = aj.value("name", std::string());
            entry.relativePath = aj.value("path", std::string());
            entry.targetMeshAsset = aj.value("target_mesh", std::string());
            if (!entry.name.empty() && !entry.relativePath.empty()) m_assets.push_back(entry);
        }
    return true;
}

Project* Project::CreateNew(const std::string& rootDir, const std::string& name)
{
    Project* project = new Project();
    project->m_rootDir = rootDir;
    project->m_name = name;

    fs::create_directories(fs::path(rootDir) / "scenes");
    fs::create_directories(project->assets_path()); // catch-all for meshes/textures until there's an Assets panel to browse a real split

    project->Save();
    return project;
}

Project* Project::OpenExisting(const std::string& rootDir)
{
    Project* project = new Project();
    if (!project->Load(rootDir))
    {
        delete project;
        return nullptr;
    }
    return project;
}
