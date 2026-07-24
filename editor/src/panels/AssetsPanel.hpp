#pragma once

#include "../EditorPanel.hpp"

// Read-only browser over Project::assets() (imported meshes/textures) — no
// project open means nothing to show. Import happens via File > Import
// Asset..., not from here (see Editor::ImportAssetFile); this panel is
// purely "what's already in the project".
class AssetsPanel : public EditorPanel
{
public:
    explicit AssetsPanel(Editor* editor) : EditorPanel("Assets", editor) {}

    void OnImGui() override;
};
