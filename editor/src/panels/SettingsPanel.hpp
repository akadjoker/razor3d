#pragma once

#include "../EditorPanel.hpp"

// Sky/time-of-day, ambient light, shadow toggles — edits
// Editor::scene_settings() directly and calls Editor::ApplySceneSettings()
// on change. The settings live on Project (project-wide, not per scene —
// see SceneSerializer/Project::settings()), not here. Sections are
// collapsible (Sky/Shadows/Post Process) to keep this from becoming one
// long wall of sliders. Docked under Inspector, see DrawDockspace().
class SettingsPanel : public EditorPanel
{
public:
    explicit SettingsPanel(Editor* editor);
    void OnImGui() override;
};
