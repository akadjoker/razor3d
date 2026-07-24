#pragma once

#include <SDL2/SDL.h>
#include <scene/Scene.hpp>
#include <scene/SceneRenderer.hpp>
#include <vector>
#include "Command.hpp"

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

private:
    void RunFrame(float dt);
    void DrawDockspace();
    void DrawMainMenuBar();

    SDL_Window* m_window;
    void* m_glContext;
    bool m_running = true;

    Scene m_scene;
    SceneRenderer m_renderer;
    CommandStack m_commands;
    Node* m_selected = nullptr; // currently selected node in Hierarchy/Inspector/gizmo; null = none

    std::vector<EditorPanel*> m_panels; // owns every panel; see BuildPanels() in Editor.cpp
    void BuildPanels();

    // demo scene populated once at startup — no scene load/save yet (see
    // the plan's "What NOT to do"), so Editor always opens onto the same
    // hand-built test scene for now
    void BuildTestScene();
};
