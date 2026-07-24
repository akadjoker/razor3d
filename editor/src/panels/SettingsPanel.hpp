#pragma once

#include "../EditorPanel.hpp"
#include "../ProjectSettings.hpp"

// Project-level config that lives outside the Node tree: sky/time-of-day,
// ambient light, shadow toggles. Edits ProjectSettings live (applied to
// Editor::renderer() every change) and can save/load it to project.json.
// Docked as a tab alongside Console — occasional-use, not part of the main
// edit workflow, see DrawDockspace().
class SettingsPanel : public EditorPanel
{
public:
    explicit SettingsPanel(Editor* editor);
    void OnImGui() override;

private:
    void Apply(); // pushes m_settings onto Editor::renderer()

    ProjectSettings m_settings;
    char m_pathBuf[256] = "project.json"; // edit buffer for the save/load path field
};
