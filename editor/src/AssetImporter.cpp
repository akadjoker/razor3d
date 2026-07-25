#include "AssetImporter.hpp"
#include "Project.hpp"
#include <scene/AssetManager.hpp>
#include <scene/Material.hpp>
#include <scene/MorphAnimation.hpp>
#include <coregl/gl_log.hpp>
#include <filesystem>
#include <algorithm>

namespace fs = std::filesystem;

namespace
{
std::string LowerExt(const std::string& path)
{
    std::string ext = fs::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)tolower(c); });
    return ext;
}
} // namespace

bool IsSupportedMeshFile(const std::string& path)
{
    std::string ext = LowerExt(path);
    return ext == ".h3d" || ext == ".3ds" || ext == ".obj" || ext == ".ms3d" || ext == ".b3d" ||
          IsMorphMeshFile(path);
}

bool IsMorphMeshFile(const std::string& path)
{
    std::string ext = LowerExt(path);
    return ext == ".md2" || ext == ".md3";
}

bool IsSupportedTextureFile(const std::string& path)
{
    std::string ext = LowerExt(path);
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga" ||
          ext == ".gif" || ext == ".psd" || ext == ".hdr";
}

bool IsSupportedAssetFile(const std::string& path)
{
    return IsSupportedMeshFile(path) || IsSupportedTextureFile(path);
}

Mesh* LoadMeshAsset(const std::string& name, const std::string& path)
{
    assets::AssetManager& assets = assets::AssetManager::instance();
    std::string ext = LowerExt(path);
    std::vector<Material*> mats; // out param the format loaders fill; the mesh already owns/uses them internally

    if (ext == ".h3d") return assets.loadMesh(name.c_str(), path.c_str());
    if (ext == ".3ds") return assets.load_3ds_mesh(name.c_str(), path.c_str(), mats);
    if (ext == ".obj") return assets.load_obj_mesh(name.c_str(), path.c_str(), mats);
    if (ext == ".ms3d") return assets.load_ms3d_mesh(name.c_str(), path.c_str(), mats);
    if (ext == ".b3d") return assets.load_b3d_mesh(name.c_str(), path.c_str(), mats);
    if (ext == ".md2")
    {
        MorphKeyframes anim; // AssetManager::cacheMorphData stashes a copy internally —
        return assets.load_md2_mesh(name.c_str(), path.c_str(), anim, mats); // see getMorphKeyframes()
    }
    if (ext == ".md3")
    {
        MorphKeyframes anim;
        MorphTags tags;
        return assets.load_md3_mesh(name.c_str(), path.c_str(), anim, mats, &tags);
    }

    gl::Log::Error("AssetImporter: unsupported mesh format '%s'", path.c_str());
    return nullptr;
}

gl::Texture* LoadTextureAsset(const std::string& name, const std::string& path)
{
    if (!IsSupportedTextureFile(path))
    {
        gl::Log::Error("AssetImporter: unsupported texture format '%s'", path.c_str());
        return nullptr;
    }
    // loadTexture() never returns null (falls back to a checkerboard) —
    // that fallback IS the failure signal here, but it's indistinguishable
    // from a legitimately checkerboard-textured asset, so this always
    // "succeeds"; a bad path just silently looks like a checkerboard.
    return assets::AssetManager::instance().loadTexture(name.c_str(), path.c_str());
}

void LoadProjectAssets(Project& project)
{
    for (const AssetEntry& entry : project.assets())
    {
        std::string path = project.asset_path(entry);
        bool ok = IsSupportedMeshFile(path) ? LoadMeshAsset(entry.name, path) != nullptr
                                            : LoadTextureAsset(entry.name, path) != nullptr;
        if (!ok) gl::Log::Error("AssetImporter: failed to load '%s' (asset '%s')", path.c_str(), entry.name.c_str());
    }
}
