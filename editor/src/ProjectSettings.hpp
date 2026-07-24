#pragma once

#include <scene/Math.hpp>
#include <string>

// Plain data + JSON persistence for editor/scene-level config that isn't
// part of the Node tree itself (lighting/sky/shadow knobs on SceneRenderer).
// Deliberately separate from — and much smaller than — the eventual scene
// node-tree serializer (still deferred, see the plan): these are a handful
// of scalars, not a graph, so they don't need the same design pass. JSON
// chosen for consistency with that future format (already decided over XML).
struct ProjectSettings
{
    bool sky_enabled = true;
    float time_of_day = 12.f; // hours, 0-24; drives the sun's light_dir (see SettingsPanel)
    Vec3 ambient_color = Vec3(0.25f, 0.28f, 0.32f);
    bool shadows_active = true;
    float shadow_normal_bias = 0.05f;

    // Returns false (and leaves *this unchanged) if the file doesn't exist
    // or fails to parse — caller keeps whatever defaults/prior values it had.
    bool Load(const std::string& path);
    void Save(const std::string& path) const;
};

// Sun direction for a given time-of-day (0-24h): rises in +X at 6h, overhead
// at 12h, sets in -X at 18h, straight down (below horizon) at 0/24h — a flat
// single-axis arc, not real solar geometry, just enough to see day/night
// sweep across the sky in the editor.
Vec3 TimeOfDayToLightDir(float hours);
