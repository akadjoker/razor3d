#pragma once

#include "../EditorPanel.hpp"
#include <string>
#include <vector>

struct AssetEntry;

// Browses Project::assets() as a real folder tree, mirroring the directory
// structure already implicit in each AssetEntry::relativePath (e.g.
// "textures/maxpayne/Brick48a.jpg") — no separate folder data structure on
// Project, this panel just groups by path prefix. No project open means
// nothing to show. Import happens via File > Import Asset...(/Folder...),
// not from here (see Editor::ImportAssetFile); this panel is purely
// "what's already in the project".
class AssetsPanel : public EditorPanel
{
public:
    explicit AssetsPanel(Editor* editor) : EditorPanel("Assets", editor) {}

    void OnImGui() override;

private:
    enum class ViewMode { List, Grid, Details };

    // Subfolder names directly under m_currentFolder (one path segment
    // past it, deduped) and the AssetEntry pointers that live directly in
    // it (not in a deeper subfolder) — recomputed every frame from
    // Project::assets(), same "no separate cache to invalidate" approach
    // as the rest of this panel.
    struct FolderContents
    {
        std::vector<std::string> subfolders;
        std::vector<const AssetEntry*> files;
    };
    FolderContents CollectFolder(const class Project& project) const;

    void DrawBreadcrumbs();
    void DrawList(const FolderContents& contents);
    void DrawGrid(const FolderContents& contents);
    void DrawDetails(const FolderContents& contents);

    ViewMode m_viewMode = ViewMode::List; // toolbar toggle at the top of OnImGui()
    std::string m_currentFolder;          // relative to assets_dir, "" = root, no trailing slash
    std::string m_selectedAsset;          // name of the highlighted row/tile, "" = none
};
