#pragma once

#include <SDL2/SDL.h>
#include <scene/Scene.hpp>
#include <scene/SceneRenderer.hpp>
#include <vector>
#include <string>
#include <filesystem>
#include "Command.hpp"
#include "Project.hpp"
#include "ProjectSettings.hpp"
#include "ImGuiFileDialog.h"

class EditorPanel;
class Node;

// Owns the edited Scene + its SceneRenderer, current selection, the
// undo/redo stack, and every dockable panel. Its per-frame function
// (run_frame, called in a loop from main.cpp) stays thin on purpose — see
// the plan's code-organization rule: event pump -> ImGui NewFrame ->
// dockspace -> each panel's OnImGui() -> Render. No panel-specific ImGui
// calls ever appear in Editor.cpp itself; if a widget doesn't belong to an
// existing panel it gets its own EditorPanel subclass instead of living
// here.
class Editor
{
public:
    Editor(SDL_Window* window, void* glContext);
    ~Editor();

    // Runs the whole application loop until the window is closed. Returns
    // once SDL_QUIT is seen (or ESC, matching every other demo/game in
    // this repo).
    void Run();

    Scene& scene() { return m_scene; }
    SceneRenderer& renderer() { return m_renderer; }
    CommandStack& commands() { return m_commands; }

    // Selection is deliberately NOT undoable (see Command.hpp) — plain
    // state, set by HierarchyPanel, read by InspectorPanel/ViewportPanel.
    Node* selected() const { return m_selected; }
    void set_selected(Node* node) { m_selected = node; }

    // Sky/ambient/shadow knobs — per-scene, saved/loaded as part of the
    // scene file (see SceneSerializer). SettingsPanel edits this directly
    // and calls ApplySceneSettings() on change.
    ProjectSettings& scene_settings() { return m_sceneSettings; }
    void ApplySceneSettings();

    // null when no project is open (BuildTestScene() fallback) — panels
    // that offer project-scoped features (import, scene list) must check.
    Project* project() { return m_project; }

private:
    void RunFrame(float dt);
    void DrawDockspace();
    void DrawMainMenuBar();
    void DrawFileDialog();
    void DrawNewSceneNamePopup();
    void DrawNewProjectSettingsPopup();
    void CreatePendingProject(); // actually creates m_pendingProjectRoot/Name once the settings popup is confirmed

    void SwitchScene(const std::string& fullPath); // saves the current scene (same project), loads fullPath, resets undo/selection/spatial index
    void SaveCurrentScene();
    void ResetSceneState(); // release_gpu + clear + drop selection/undo history, no save/load
    bool OpenProjectAt(const std::string& rootDir); // used by Open Project, Recent Projects, and auto-reopen on launch
    void ImportAssetFile(const std::string& sourcePath); // copies into the project's assets dir, registers + loads it
    std::filesystem::path BrowseStartDir() const; // AppSettings' last browsed folder, falling back to cwd

    SDL_Window* m_window;
    void* m_glContext;
    bool m_running = true;

    Scene m_scene;
    SceneRenderer m_renderer;
    CommandStack m_commands;
    ProjectSettings m_sceneSettings;
    Node* m_selected = nullptr; // currently selected node in Hierarchy/Inspector/gizmo; null = none

    std::vector<EditorPanel*> m_panels; // owns every panel; see BuildPanels() in Editor.cpp
    void BuildPanels();

    // demo scene populated once at startup — the fallback shown whenever no
    // Project is open (m_project == nullptr)
    void BuildTestScene();

    Project* m_project = nullptr;
    ImGuiFileDialog m_fileDialog;
    enum class PendingFileOp { None, NewProject, OpenProject, ImportAsset } m_pendingFileOp = PendingFileOp::None;
    bool m_showNewSceneNamePopup = false;
    char m_newSceneNameBuf[128] = "Scene";

    bool m_showNewProjectSettingsPopup = false;
    std::string m_pendingProjectParentDir; // folder chosen in the dialog — the project gets its OWN subfolder under this, named m_pendingProjectNameBuf
    char m_pendingProjectNameBuf[128] = "NewProject";
};
