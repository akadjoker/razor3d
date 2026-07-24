#include "ProjectSettings.hpp"
#include <json.hpp>
#include <fstream>
#include <cmath>

using json = nlohmann::json;

bool ProjectSettings::Load(const std::string& path)
{
    std::ifstream f(path);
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

    sky_enabled = j.value("sky_enabled", sky_enabled);
    time_of_day = j.value("time_of_day", time_of_day);
    shadows_active = j.value("shadows_active", shadows_active);
    shadow_normal_bias = j.value("shadow_normal_bias", shadow_normal_bias);
    if (j.contains("ambient_color") && j["ambient_color"].is_array() && j["ambient_color"].size() == 3)
    {
        ambient_color.x = j["ambient_color"][0].get<float>();
        ambient_color.y = j["ambient_color"][1].get<float>();
        ambient_color.z = j["ambient_color"][2].get<float>();
    }
    return true;
}

void ProjectSettings::Save(const std::string& path) const
{
    json j;
    j["sky_enabled"] = sky_enabled;
    j["time_of_day"] = time_of_day;
    j["shadows_active"] = shadows_active;
    j["shadow_normal_bias"] = shadow_normal_bias;
    j["ambient_color"] = {ambient_color.x, ambient_color.y, ambient_color.z};

    std::ofstream f(path);
    f << j.dump(4);
}

Vec3 TimeOfDayToLightDir(float hours)
{
    // sun angle: 0h/24h = midnight (sun straight down), 12h = noon (straight
    // up) — half a revolution over the day, swept in the X-Y plane so the
    // sun rises/sets along +X/-X, matching the default demo camera facing -Z
    float angle = (hours / 24.f) * 2.f * 3.14159265f - (3.14159265f * 0.5f);
    float sunHeight = sinf(angle);   // + above horizon, - below
    float sunX = cosf(angle);
    // set_light_dir() is the direction the light TRAVELS (away from the
    // sun), so this is the sun position negated
    return Vec3(-sunX, -sunHeight, -0.3f).normalized();
}
