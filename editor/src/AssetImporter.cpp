#include "AssetImporter.hpp"
#include "Project.hpp"
#include <scene/AssetManager.hpp>
#include <scene/Material.hpp>
#include <scene/MorphAnimation.hpp>
#include <scene/SkinnedMesh.hpp>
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
          ext == ".gltf" || ext == ".glb" || ext == ".iqm" || IsMorphMeshFile(path);
}

bool IsMorphMeshFile(const std::string& path)
{
    std::string ext = LowerExt(path);
    return ext == ".md2" || ext == ".md3";
}

bool IsSkeletalCandidateFile(const std::string& path)
{
    std::string ext = LowerExt(path);
    return ext == ".h3d" || ext == ".b3d" || ext == ".ms3d" || ext == ".gltf" || ext == ".glb" ||
          ext == ".iqm";
}

bool IsAnimationFile(const std::string& path) { return LowerExt(path) == ".anim"; }

bool IsSupportedTextureFile(const std::string& path)
{
    std::string ext = LowerExt(path);
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga" ||
          ext == ".gif" || ext == ".psd" || ext == ".hdr";
}

bool IsSupportedAssetFile(const std::string& path)
{
    return IsSupportedMeshFile(path) || IsSupportedTextureFile(path) || IsAnimationFile(path);
}

bool LoadMeshAsset(const std::string& name, const std::string& path, Mesh*& outMesh,
                   SkinnedMesh*& outSkinned)
{
    outMesh = nullptr;
    outSkinned = nullptr;
    assets::AssetManager& assets = assets::AssetManager::instance();
    std::string ext = LowerExt(path);
    std::vector<Material*> mats; // out param the format loaders fill; the mesh already owns/uses them internally

    // .h3d/.b3d/.ms3d can be EITHER a static mesh or a skeletal one (same
    // magic bytes — telling them apart needs an actual chunk-content
    // parse, which loadSkinnedMesh() already does internally); .gltf/.glb/
    // .iqm are always skeletal, no static fallback exists for them here.
    if (IsSkeletalCandidateFile(path))
    {
        outSkinned = assets.loadSkinnedMesh(name.c_str(), path.c_str());
        if (outSkinned) return true;
        if (ext == ".gltf" || ext == ".glb" || ext == ".iqm") return false; // no static fallback
        // fall through to the static loaders below for h3d/b3d/ms3d
    }

    if (ext == ".h3d") outMesh = assets.loadMesh(name.c_str(), path.c_str());
    else if (ext == ".3ds") outMesh = assets.load_3ds_mesh(name.c_str(), path.c_str(), mats);
    else if (ext == ".obj") outMesh = assets.load_obj_mesh(name.c_str(), path.c_str(), mats);
    else if (ext == ".ms3d") outMesh = assets.load_ms3d_mesh(name.c_str(), path.c_str(), mats);
    else if (ext == ".b3d") outMesh = assets.load_b3d_mesh(name.c_str(), path.c_str(), mats);
    else if (ext == ".md2")
    {
        MorphKeyframes anim; // AssetManager::cacheMorphData stashes a copy internally —
        outMesh = assets.load_md2_mesh(name.c_str(), path.c_str(), anim, mats); // see getMorphKeyframes()
    }
    else if (ext == ".md3")
    {
        MorphKeyframes anim;
        MorphTags tags;
        outMesh = assets.load_md3_mesh(name.c_str(), path.c_str(), anim, mats, &tags);
    }
    else
    {
        gl::Log::Error("AssetImporter: unsupported mesh format '%s'", path.c_str());
        return false;
    }
    return outMesh != nullptr;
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
        if (IsAnimationFile(entry.relativePath)) continue; // second pass below, after every mesh is loaded
        std::string path = project.asset_path(entry);
        bool ok;
        if (IsSupportedMeshFile(path))
        {
            Mesh* m = nullptr;
            SkinnedMesh* sk = nullptr;
            ok = LoadMeshAsset(entry.name, path, m, sk);
        }
        else
        {
            ok = LoadTextureAsset(entry.name, path) != nullptr;
        }
        if (!ok) gl::Log::Error("AssetImporter: failed to load '%s' (asset '%s')", path.c_str(), entry.name.c_str());
    }

    // second pass: attach every .anim file to the SkinnedMesh asset it was
    // pointed at from the Inspector (see AssetEntry::targetMeshAsset) — the
    // mesh itself is guaranteed resident by now since meshes are always
    // loaded in the first pass above, regardless of manifest order.
    assets::AssetManager& assets = assets::AssetManager::instance();
    for (const AssetEntry& entry : project.assets())
    {
        if (!IsAnimationFile(entry.relativePath) || entry.targetMeshAsset.empty()) continue;
        std::string path = project.asset_path(entry);
        if (!assets.loadAnimation(entry.targetMeshAsset.c_str(), path.c_str()))
            gl::Log::Error("AssetImporter: failed to attach animation '%s' to mesh '%s'", path.c_str(),
                           entry.targetMeshAsset.c_str());
    }
}
