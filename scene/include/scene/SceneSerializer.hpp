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
    Torus
};

const char* PrimitiveTypeName(PrimitiveType type);

// Creates a MeshInstance under `parent` with a fresh AssetManager mesh
// (name minted internally, never `name` itself — AssetManager::create*()
// returns the EXISTING mesh on a name collision, which would silently
// reuse another instance's geometry/size).
MeshInstance* CreatePrimitiveMeshInstance(Node* parent, PrimitiveType type, const std::string& name);
Camera3D* CreateCamera(Node* parent, const std::string& name);
// Instances an already-imported asset — assetName must already be
// registered in AssetManager. Null if it isn't.
MeshInstance* CreateAssetMeshInstance(Node* parent, const std::string& name, const std::string& assetName);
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
