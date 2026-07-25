#pragma once

#include <string>
#include <vector>
#include "ProjectSettings.hpp"

struct SceneEntry
{
    std::string name;
    std::string relativePath; // relative to <root>/scenes/
};

struct AssetEntry
{
    std::string name;         // key it's registered under in AssetManager — never the raw filename (see AssetImporter)
    std::string relativePath; // relative to <root>/<assets_dir()>
    // only meaningful when this entry is a .anim file: the SkinnedMesh
    // asset `name` it should be merged into via AssetManager::loadAnimation()
    // — set from the Inspector's "Attach Animation" action (see
    // DrawSkinnedMesh in InspectorPanel.cpp), applied by AssetImporter::
    // LoadProjectAssets() on project open, AFTER every mesh asset is
    // loaded (an anim file has no meaning without its target mesh already
    // resident). Empty for every other asset type.
    std::string targetMeshAsset;
};

// A project = a root folder + an ordered list of scene files + which one is
// active. Persisted as <root>/project.json. Scene content itself is handled
// separately by SceneSerializer.
class Project
{
public:
    static Project* CreateNew(const std::string& rootDir, const std::string& name);
    static Project* OpenExisting(const std::string& rootDir); // nullptr if <rootDir>/project.json is missing/invalid

    const std::string& name() const { return m_name; }
    const std::string& root_dir() const { return m_rootDir; }
    std::vector<SceneEntry>& scenes() { return m_scenes; }
    const std::vector<SceneEntry>& scenes() const { return m_scenes; }

    // Folder (relative to root_dir) meshes/textures/etc. get imported into
    // — a single catch-all until there's an Assets panel to browse a real
    // per-type split. Renaming it moves nothing on disk, just changes where
    // future imports/lookups go — the caller is responsible for actually
    // moving existing files first if they want them to stay found.
    const std::string& assets_dir() const { return m_assetsDir; }
    void set_assets_dir(const std::string& dir) { m_assetsDir = dir; }
    std::string assets_path() const; // full path: <root>/<assets_dir>()

    int active_index() const { return m_activeIndex; }
    void set_active_index(int index) { m_activeIndex = index; }
    std::string active_scene_path() const; // full path, empty if no active scene

    // Adds a new scene entry (unique file name derived from `name`) and
    // returns its full file path — caller still has to write actual scene
    // content to it (see SceneSerializer::SaveScene).
    std::string AddScene(const std::string& name);

    std::string scene_path(const SceneEntry& entry) const; // <root>/scenes/<relativePath>

    // Imported mesh/texture files this project knows about — registered
    // once into AssetManager when the project opens (see AssetImporter),
    // referenced by name from scene files afterward. Import (copying the
    // source file into assets_path() and loading it) is AssetImporter's
    // job, not Project's — this is just the manifest.
    std::vector<AssetEntry>& assets() { return m_assets; }
    const std::vector<AssetEntry>& assets() const { return m_assets; }
    std::string asset_path(const AssetEntry& entry) const; // <root>/<assets_dir>/<relativePath>
    // Registers a unique name (deduped against existing entries) for
    // fileName and returns it — caller still has to actually place the file
    // at asset_path() for that entry and load it into AssetManager.
    std::string AddAsset(const std::string& fileName);

    // Sky/shadow/post-process config — one set per PROJECT (shared by every
    // scene in it), not per scene. Saved/loaded as part of project.json;
    // caller (Editor) must call Save() itself after changing this to
    // persist the edit.
    ProjectSettings& settings() { return m_settings; }
    const ProjectSettings& settings() const { return m_settings; }

    bool Save() const;

private:
    std::string m_rootDir;
    std::string m_name;
    std::vector<SceneEntry> m_scenes;
    int m_activeIndex = -1;
    std::string m_assetsDir = "assets";
    ProjectSettings m_settings;
    std::vector<AssetEntry> m_assets;

    bool Load(const std::string& rootDir);
};
