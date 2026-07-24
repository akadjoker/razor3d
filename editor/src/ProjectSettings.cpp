#include "ProjectSettings.hpp"
#include <cmath>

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
