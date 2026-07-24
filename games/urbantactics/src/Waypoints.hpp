#pragma once

// Patrol route file I/O for the in-game waypoint editor (TAB free cam, N
// place, BACKSPACE undo, DELETE clear all, F5 save — see main.cpp).
// Simplified from games/hoverjet's Waypoints.hpp (same idea, that one also
// stores a per-point facing yaw for its race gates — patrol waypoints don't
// need one, an enemy just walks through them). Placement order IS route
// order: a human clicking points in the world already knows the right
// order, no ordering heuristic needed.

#include <scene/ByteArray.hpp>
#include <scene/Filesystem.hpp>
#include <scene/Math.hpp>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace waypoints
{

inline bool save_route(const char* path, const std::vector<Vec3>& pos)
{
    static const char* kPrefixes[] = {"", "../", "../../", "../../../"};
    for (const char* prefix : kPrefixes)
    {
        std::string full = std::string(prefix) + path;
        FILE* f = fopen(full.c_str(), "w");
        if (!f) continue;
        for (const Vec3& p : pos)
            fprintf(f, "%f %f %f\n", p.x, p.y, p.z);
        fclose(f);
        printf("waypoints: route saved to '%s' (%d points)\n", full.c_str(), (int)pos.size());
        return true;
    }
    return false;
}

inline bool load_route(const char* path, std::vector<Vec3>& pos)
{
    pos.clear();
    scene::ByteArray bytes;
    if (!fs::getFilesystem().readFile(path, bytes)) return false;
    std::istringstream in(std::string((const char*)bytes.data(), bytes.size()));
    float x, y, z;
    while (in >> x >> y >> z)
        pos.push_back(Vec3(x, y, z));
    return pos.size() >= 2; // a patrol loop just needs 2+ points
}

} // namespace waypoints
