#pragma once

#include <scene/Math.hpp>

// Sky/ambient/shadow config that isn't part of the Node tree itself — lives
// on Editor (see Editor::scene_settings()), saved/loaded as part of the
// scene file by SceneSerializer.
struct ProjectSettings
{
    bool sky_enabled = true;
    float time_of_day = 12.f; // hours, 0-24; drives the sun's light_dir (see SettingsPanel)
    Vec3 ambient_color = Vec3(0.25f, 0.28f, 0.32f);
    bool shadows_active = true;
    float shadow_normal_bias = 0.05f;

    // SceneRenderer::enable_shadows() args — changing any of these means
    // re-calling it (reallocates the shadow map), see Editor::ApplySceneSettings().
    int shadow_cascades = 4;
    int shadow_resolution = 2048;
    float shadow_distance = 200.f;

    // SceneRenderer::enable_post() args + their runtime params. NOTE: only
    // wired up to actually render on the SCREEN path (SceneRenderer::render())
    // today — the editor viewport uses draw_view() with its own plain FBO,
    // which never runs the post chain at all, so these are stored/toggleable
    // here but currently have NO visible effect in the editor. Making them
    // show up in the viewport needs SceneRenderer's post chain (currently
    // hardcoded around render()'s screen output) to accept an arbitrary
    // output target — a bigger follow-up, not part of this pass.
    bool ssao_enabled = false;
    float ssao_radius = 0.5f;
    float ssao_strength = 0.8f;
    bool bloom_enabled = false;
    float bloom_threshold = 1.0f;
    float bloom_intensity = 0.6f;
    bool godrays_enabled = false;
};

// Sun direction for a given time-of-day (0-24h): rises in +X at 6h, overhead
// at 12h, sets in -X at 18h, straight down (below horizon) at 0/24h — a flat
// single-axis arc, not real solar geometry, just enough to see day/night
// sweep across the sky in the editor.
Vec3 TimeOfDayToLightDir(float hours);
