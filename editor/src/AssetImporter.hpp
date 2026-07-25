#pragma once

#include <string>

namespace gl
{
class Texture;
}
class Project;
class Mesh;
class SkinnedMesh;

// Static mesh formats AssetManager can load from a file (see its
// load_*_mesh methods): the engine's native .h3d, plus .3ds/.obj/.ms3d/.b3d,
// the vertex/morph-animated .md2/.md3 (see IsMorphMeshFile below — a
// MorphMeshInstance, not a plain MeshInstance, gets created for those), and
// the skeletal formats (see IsSkeletalCandidateFile below) — .h3d/.b3d/.ms3d
// can be EITHER static or skeletal (same file extension, different chunk
// content), while .gltf/.glb/.iqm are always skeletal.
bool IsSupportedMeshFile(const std::string& path);

// The subset of IsSupportedMeshFile() that's vertex/morph-animated
// (MD2/MD3) rather than static — CreateAssetMeshInstance() checks this to
// decide whether to build a MorphMeshInstance instead of a plain
// MeshInstance for a given imported asset.
bool IsMorphMeshFile(const std::string& path);

// Extensions LoadMeshAsset() tries AssetManager::loadSkinnedMesh() on
// first (see its own comment for why "try skeletal, fall back to static"
// beats a cheap extension-only guess: .h3d/.b3d/.ms3d share their static
// and skeletal forms' magic bytes, so telling them apart needs an actual
// chunk-content parse, which loadSkinnedMesh() already does). .gltf/.glb/
// .iqm have no static-mesh fallback in this editor at all.
bool IsSkeletalCandidateFile(const std::string& path);

// AssetManager::loadAnimation()'s companion clip file — never loaded on
// its own; see AssetEntry::targetMeshAsset and LoadProjectAssets() below.
bool IsAnimationFile(const std::string& path);

// Anything stb_image decodes (see AssetManager::loadTexture) — PNG/JPG/BMP/
// TGA/GIF/PSD/HDR/...
bool IsSupportedTextureFile(const std::string& path);

// Any of the above (mesh, texture, or .anim).
bool IsSupportedAssetFile(const std::string& path);

// Loads `path` into AssetManager under `name` (dispatched by extension).
// For .h3d/.b3d/.ms3d, tries the skeletal loader first and falls back to
// the static one on failure (see IsSkeletalCandidateFile); for .gltf/.glb/
// .iqm, skeletal only. Exactly one of outMesh/outSkinned is set on
// success; both null on failure (unsupported extension or the loader
// itself failed, both already logged by the loader) — out-params instead
// of a variant/pair, same convention as the rest of this codebase.
bool LoadMeshAsset(const std::string& name, const std::string& path, Mesh*& outMesh,
                   SkinnedMesh*& outSkinned);
gl::Texture* LoadTextureAsset(const std::string& name, const std::string& path);

// Registers every asset in project.assets() into AssetManager, by name —
// call once when a project opens, before loading any scene that might
// reference them. Dispatches each entry to LoadMeshAsset or
// LoadTextureAsset by extension; a second pass then applies every .anim
// entry's targetMeshAsset via AssetManager::loadAnimation(), after every
// mesh asset (including the target skinned meshes) is already resident.
void LoadProjectAssets(Project& project);
