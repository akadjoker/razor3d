#pragma once

#include <string>

namespace gl
{
class Texture;
}
class Project;
class Mesh;

// Static mesh formats AssetManager can load from a file (see its
// load_*_mesh methods): the engine's native .h3d, plus .3ds/.obj/.ms3d/.b3d.
// Skinned/animated formats (gltf, iqm, md2/md3 with keyframes) and BSP
// aren't covered — no editor node type represents them yet.
bool IsSupportedMeshFile(const std::string& path);

// Anything stb_image decodes (see AssetManager::loadTexture) — PNG/JPG/BMP/
// TGA/GIF/PSD/HDR/...
bool IsSupportedTextureFile(const std::string& path);

// Either of the above.
bool IsSupportedAssetFile(const std::string& path);

// Loads `path` into AssetManager under `name` (dispatched by extension) —
// null on failure (unsupported extension or the loader itself failed, both
// already logged by the loader). Returned Mesh is upload()-ready.
Mesh* LoadMeshAsset(const std::string& name, const std::string& path);
gl::Texture* LoadTextureAsset(const std::string& name, const std::string& path);

// Registers every asset in project.assets() into AssetManager, by name —
// call once when a project opens, before loading any scene that might
// reference them. Dispatches each entry to LoadMeshAsset or
// LoadTextureAsset by extension.
void LoadProjectAssets(Project& project);
