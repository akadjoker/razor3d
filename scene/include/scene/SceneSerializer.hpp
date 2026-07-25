#pragma once

#include <string>

class Scene;
class Node;
class MeshInstance;
class Camera3D;
class PointLight;
class SpotLight;

// JSON scene save/load — covers transform-only nodes, primitive-mesh
// instances with a flat-color material, cameras, and point/spot lights.
// Terrain, water, particles, ribbon trails, billboards, BSP etc. aren't
// covered yet — nothing constructs those from a save file (or serializes
// them back) here.
enum class PrimitiveType
{
    Cube,
    Sphere,
    Plane,
    Cylinder,
    Cone,
    Capsule,
    Torus,
    Heightfield
};

const char* PrimitiveTypeName(PrimitiveType type);

// Every parameter AssetManager::create*() itself takes for a given
// primitive, not just its overall size — segment counts included, so a
// shape created through this doesn't silently end up coarser/less
// configurable than one built by calling AssetManager directly.
// Meaning of each field depends on `type`:
//   Cube:     x/y/z = width/height/depth, rest unused
//   Sphere:   x = radius, segments_a = rings, segments_b = slices
//   Plane:    x/y = width/depth, uv_tiles, segments_a/b = segX/segZ
//   Cylinder: x/y = radius/height, segments_b = slices
//   Cone:     x/y = radius/height, segments_b = slices
//   Capsule:  x/y = radius/height, segments_a = rings, segments_b = slices
//   Torus:    x/y = major/minor radius, segments_a/b = major/minor segments
//   Heightfield: x = cellSize, uv_tiles, height_scale, heightmap = path to
//     the source image (resolved through fs::getFilesystem() — the caller
//     is responsible for that resolving correctly, e.g. Editor registers
//     the open Project's assets_dir as a search folder; see OpenProjectAt)
// segments_a/b <= 0 anywhere they ARE used means "unspecified" — callers
// reading a value back (e.g. LoadNode, for scene files saved before this
// existed) fall back to DefaultPrimitiveDims(type)'s own count for it.
struct PrimitiveDims
{
    float x, y, z;
    float uv_tiles;
    int segments_a, segments_b;
    std::string heightmap; // Heightfield only, empty otherwise
    float height_scale;    // Heightfield only — world units of height per 1.0 pixel luminance
    PrimitiveDims(float x_ = 1.f, float y_ = 1.f, float z_ = 1.f, int segA = 0, int segB = 0, float uvTiles_ = 1.f,
                 std::string heightmap_ = std::string(), float heightScale_ = 5.f)
        : x(x_), y(y_), z(z_), uv_tiles(uvTiles_), segments_a(segA), segments_b(segB),
          heightmap(std::move(heightmap_)), height_scale(heightScale_)
    {
    }
};

// Per-type default dims, segment counts included — matches
// AssetManager::create*()'s own defaults exactly. Exposed publicly so UI
// code (the Inspector's shape picker) never has to duplicate these.
PrimitiveDims DefaultPrimitiveDims(PrimitiveType type);

class Mesh;
// The mesh-only half of CreatePrimitiveMeshInstance below — no node
// created/parented. Name minted internally from `baseName`, same collision
// reasoning as CreatePrimitiveMeshInstance's own doc comment.
Mesh* CreatePrimitiveMeshAsset(PrimitiveType type, const std::string& baseName, const PrimitiveDims& dims);

// Creates a MeshInstance under `parent` with a fresh AssetManager mesh
// (name minted internally, never `name` itself — AssetManager::create*()
// returns the EXISTING mesh on a name collision, which would silently
// reuse another instance's geometry/size). `dims` null = every type's own
// default size (matches AssetManager::create*()'s own defaults).
MeshInstance* CreatePrimitiveMeshInstance(Node* parent, PrimitiveType type, const std::string& name,
                                          const PrimitiveDims* dims = nullptr);
Camera3D* CreateCamera(Node* parent, const std::string& name);
// Instances an already-imported asset — assetName must already be
// registered in AssetManager. Null if it isn't.
MeshInstance* CreateAssetMeshInstance(Node* parent, const std::string& name, const std::string& assetName);
// nullptr if `assetName` isn't a resident SkinnedMesh (see AssetManager::
// getSkinnedMesh) — check this BEFORE CreateAssetMeshInstance() when the
// caller doesn't already know which kind of asset `assetName` is (the two
// registries are separate; a name is never in both).
class SkinnedMeshInstance;
SkinnedMeshInstance* CreateAssetSkinnedMeshInstance(Node* parent, const std::string& name,
                                                    const std::string& assetName);
PointLight* CreatePointLight(Node* parent, const std::string& name);
SpotLight* CreateSpotLight(Node* parent, const std::string& name);

// Sky/shadow/post-process renderer config is NOT part of the node tree and
// isn't touched here — callers that keep their own copy of that (see
// ProjectSettings in the editor) own saving/loading it separately.
bool SaveScene(Scene& scene, const std::string& path);
bool LoadScene(Scene& scene, const std::string& path);

// Deep-clones `source` (its whole subtree — same primitive/asset/material
// data, own new mesh instance for primitives so it doesn't share geometry
// authored size-wise with the original) as a new child of `newParent`.
// Implemented via the same JSON round-trip as Save/LoadScene, not a
// separate per-node-type copy — one clone path to keep correct as new node
// types gain fields. Needs `scene` to create any new Materials into.
Node* CloneNode(Node* source, Node* newParent, Scene& scene);
