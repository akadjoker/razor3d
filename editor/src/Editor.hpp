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
#include <scene/SceneSerializer.hpp>

class EditorPanel;
class Node;
namespace gl { class Texture; }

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
    void set_selected(Node* node)
    {
        m_selected = node;
        m_selectedSurface = -1; // a previous mesh's surface index means nothing on a different node
        m_selectedWaypoint = -1; // same idea, for WayPointNode's point list
    }

    // Blender-style 3D cursor — ViewportPanel moves it (Shift+Click), and
    // HierarchyPanel's Create menu spawns new nodes here instead of always
    // at the world origin. Not undoable, same reasoning as selection above.
    const Vec3& cursor_pos() const { return m_cursorPos; }
    void set_cursor_pos(const Vec3& pos) { m_cursorPos = pos; }

    // Which Surface of the selected MeshInstance's mesh the Inspector's
    // Surfaces list has picked, -1 = none — ViewportPanel draws that one
    // surface's bounds highlighted. Reset whenever selection changes so a
    // stale index from a previous mesh never leaks onto another one.
    int selected_surface() const { return m_selectedSurface; }
    void set_selected_surface(int index) { m_selectedSurface = index; }

    // Which point of the selected WayPointNode is being edited, -1 = none
    // (whole-node gizmo instead) — set by the Inspector's point list or by
    // clicking a point marker directly in the Viewport. Same "reset on
    // selection change" precedent as selected_surface() above.
    int selected_waypoint() const { return m_selectedWaypoint; }
    void set_selected_waypoint(int index) { m_selectedWaypoint = index; }

    // Grass paint tool state — toggled from the Inspector's Grass System
    // section, consumed by ViewportPanel while the selected node is a
    // GrassSystemNode (see the paint stroke handling in ViewportPanel.cpp).
    // Not undoable itself (it's a tool mode, same tier as selection); the
    // clumps a stroke actually adds ARE undoable, one command per stroke.
    bool grass_paint_active() const { return m_grassPaintActive; }
    void set_grass_paint_active(bool active) { m_grassPaintActive = active; }
    float& grass_brush_radius() { return m_grassBrushRadius; }
    float& grass_brush_density() { return m_grassBrushDensity; } // clumps added per paint tick
    float& grass_brush_min_size() { return m_grassBrushMinSize; }
    float& grass_brush_max_size() { return m_grassBrushMaxSize; }

    // Tree paint tool state — same shape as the Grass paint tool above,
    // consumed by ViewportPanel while the selected node is a
    // TreeSystemNode. random_atlas picks a uniformly random atlas cell per
    // painted tree (matches fillArea()'s own scatter behavior); off, every
    // painted tree uses atlas_col/atlas_row fixed — lets a user paint one
    // species/variant deliberately instead of always getting a random mix.
    bool tree_paint_active() const { return m_treePaintActive; }
    void set_tree_paint_active(bool active) { m_treePaintActive = active; }
    float& tree_brush_radius() { return m_treeBrushRadius; }
    float& tree_brush_density() { return m_treeBrushDensity; } // trees added per paint tick
    float& tree_brush_min_size() { return m_treeBrushMinSize; }
    float& tree_brush_max_size() { return m_treeBrushMaxSize; }
    bool& tree_paint_random_atlas() { return m_treePaintRandomAtlas; }
    int& tree_paint_atlas_col() { return m_treePaintAtlasCol; }
    int& tree_paint_atlas_row() { return m_treePaintAtlasRow; }

    // TerrainLod height-paint tool state — consumed by ViewportPanel while
    // the selected node is a TerrainLodNode. LMB raises, Shift+LMB lowers,
    // Ctrl+LMB smooths (radius shared, strength/smooth iterations each
    // their own field) — a real sculpt brush, not just placement like the
    // Grass/Tree brushes above. One undo command per whole stroke, storing
    // the entire heightmap before/after (see TerrainLodNode::height_data()).
    bool terrainlod_paint_active() const { return m_terrainLodPaintActive; }
    void set_terrainlod_paint_active(bool active) { m_terrainLodPaintActive = active; }
    float& terrainlod_brush_radius() { return m_terrainLodBrushRadius; }
    float& terrainlod_brush_strength() { return m_terrainLodBrushStrength; } // height delta per tick
    int& terrainlod_smooth_iterations() { return m_terrainLodSmoothIterations; }

    // Writes `mi`'s current mesh+materials out as a new .h3d Project asset
    // (MeshLoader::save) and switches `mi` onto the freshly-saved copy. A
    // no-op without a Project or a mesh to save.
    void SaveMeshInstanceAsH3D(class MeshInstance* mi);

    // Converts an already-imported Project asset (obj/3ds/ms3d/b3d) to a
    // new .h3d asset, as currently loaded (no per-instance edits, since an
    // asset by itself has none) — called from AssetsPanel's right-click
    // menu on a known mesh format.
    void SaveAssetAsH3D(const std::string& assetName);

    // Builds a primitive mesh (see SceneSerializer::CreatePrimitiveMeshAsset)
    // and assigns it to `mi`, which must not already have a mesh — called
    // once from the Inspector's shape/dims picker Create button. No-op if
    // `mi` already has a mesh (the button that calls this is disabled in
    // that case, but this guards the API itself too, not just the UI).
    void CreatePrimitiveOnInstance(class MeshInstance* mi, PrimitiveType type, const PrimitiveDims& dims);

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
    bool m_focusViewportNextFrame = false; // see its set site in DrawDockspace()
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
    void ImportAssetFolder(const std::string& dirPath); // ImportAssetFile() for every supported file found under dirPath (recursive)
    void RegisterMeshTextures(class Mesh* mesh); // registers a just-loaded mesh's own texture loads (e.g. OBJ map_Kd) as Project assets if not already tracked
    void RegisterSkinnedMeshTextures(class SkinnedMesh* mesh); // same, for a just-loaded skeletal mesh's materials
    void RegisterMaterialTextures(const std::vector<class Material*>& mats); // shared by both above
    void RegisterExternalTexture(gl::Texture* tex); // helper for the above, one texture at a time
    class Mesh* WriteMeshAsH3DAsset(const std::string& baseName, class Mesh* mesh,
                                    const std::vector<class Material*>& materials,
                                    std::string* outAssetName = nullptr); // shared by SaveMeshInstanceAsH3D/SaveAssetAsH3D
    std::filesystem::path BrowseStartDir() const; // AppSettings' last browsed folder, falling back to cwd

    SDL_Window* m_window;
    void* m_glContext;
    bool m_running = true;

    Scene m_scene;
    SceneRenderer m_renderer;
    CommandStack m_commands;
    ProjectSettings m_sceneSettings;
    Node* m_selected = nullptr; // currently selected node in Hierarchy/Inspector/gizmo; null = none
    Vec3 m_cursorPos = Vec3(0.f, 0.f, 0.f); // Blender-style 3D cursor, see cursor_pos()
    int m_selectedSurface = -1; // see selected_surface()
    int m_selectedWaypoint = -1; // see selected_waypoint()
    bool m_grassPaintActive = false;
    float m_grassBrushRadius = 3.f, m_grassBrushDensity = 6.f;
    float m_grassBrushMinSize = 0.6f, m_grassBrushMaxSize = 1.2f;
    bool m_treePaintActive = false;
    float m_treeBrushRadius = 6.f, m_treeBrushDensity = 1.5f;
    float m_treeBrushMinSize = 4.f, m_treeBrushMaxSize = 8.f;
    bool m_treePaintRandomAtlas = true;
    int m_treePaintAtlasCol = 0, m_treePaintAtlasRow = 0;
    bool m_terrainLodPaintActive = false;
    float m_terrainLodBrushRadius = 15.f, m_terrainLodBrushStrength = 2.f;
    int m_terrainLodSmoothIterations = 2;

    std::vector<EditorPanel*> m_panels; // owns every panel; see BuildPanels() in Editor.cpp
    void BuildPanels();

    // demo scene populated once at startup — the fallback shown whenever no
    // Project is open (m_project == nullptr)
    void BuildTestScene();

    Project* m_project = nullptr;
    ImGuiFileDialog m_fileDialog;
    enum class PendingFileOp { None, NewProject, OpenProject, ImportAsset, ImportFolder } m_pendingFileOp = PendingFileOp::None;
    bool m_showNewSceneNamePopup = false;
    char m_newSceneNameBuf[128] = "Scene";

    bool m_showNewProjectSettingsPopup = false;
    std::string m_pendingProjectParentDir; // folder chosen in the dialog — the project gets its OWN subfolder under this, named m_pendingProjectNameBuf
    char m_pendingProjectNameBuf[128] = "NewProject";
};
