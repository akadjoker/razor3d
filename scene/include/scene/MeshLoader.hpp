#pragma once

#include "scene/Math.hpp"
#include <string>
#include <vector>

class Mesh;
class Material;

// Reads/writes the engine's binary mesh format. Files also come from the
// offline exporter tool (exporter/, assimp-based) — the engine itself only
// parses/emits chunks, zero import libraries at runtime, so builds and load
// times stay fast. save() is the in-editor counterpart: round-trips an
// already-loaded Mesh (with any in-editor material edits) back to disk,
// independent of whatever format it was originally imported from.
//
// Format (little-endian): MESH magic + version, then chunks of
// [u32 id][u32 length][payload]:
//   MATS — material table (name, diffuse, specular, shininess, textures;
//          version >= 200 additionally has kind/extra0/extra1/normal_map;
//          version >= 300 additionally has lightmap_texture — see
//          MaterialDesc below)
//   SKEL — skeleton (skipped here; skinned meshes come later)
//   BUFF — one surface: material index, flags, then nested VRTS
//          (pos/normal/uv), IDXS (u32), and (version >= 300, optional)
//          LMUV (lightmap UV2, one Vec2 per vertex, same order as VRTS)
//          chunks, SKIN when skinned
class MeshLoader
{
public:
    // What the file says about each material slot. The game maps the
    // texture names to real textures (AssetManager) and builds Materials.
    // kind/extra0/extra1/normal_map are only present in files saved at
    // version >= 200; lightmap_texture only in files saved at version >=
    // 300 (MeshLoader::save always writes the current version); older
    // files default to kind=Basic and leave them at zero/empty.
    // kind: 0 = Basic, 1 = Reflective (extra0 = reflectivity), 2 = PBR
    // (extra0 = metallic, extra1 = roughness, normal_map = its texture).
    struct MaterialDesc
    {
        std::string name;
        Vec3 diffuse = Vec3(1.f, 1.f, 1.f);
        Vec3 specular = Vec3(0.f, 0.f, 0.f);
        float shininess = 32.f;
        std::vector<std::string> textures;
        int kind = 0;
        float extra0 = 0.f;
        float extra1 = 0.f;
        std::string normal_map;
        std::string lightmap_texture; // baked lightmap (version >= 300), empty = none
    };

    // Fills `out` with one surface per BUFF chunk (material_slot = the
    // file's material index), computes per-surface bounds and tangents.
    // Does NOT upload — call out.upload() with a live GL context.
    // Errors are reported through gl::Log.
    static bool load(const char* path, Mesh& out, std::vector<MaterialDesc>* materials = nullptr);

    // Writes `mesh`'s current CPU-side vertex/index/surface data (see
    // Mesh::vertices()/indices()/surfaces(), all still needed — this fails
    // if free_cpu() was ever called) plus `materials` (must be indexed the
    // same way mesh's Surface::material_slot values are, one entry per
    // slot) to `path` as a version-200 .h3d. Diffuse/normal-map textures
    // are referenced by whatever name they're registered under in
    // AssetManager (see AssetManager::nameForTexture) — the caller is
    // responsible for that name resolving relative to `path`'s own
    // directory on load (matches how Import/RegisterExternalTexture keep
    // texture asset names relative to the project's assets_dir).
    static bool save(const char* path, const Mesh& mesh, const std::vector<Material*>& materials);
};
