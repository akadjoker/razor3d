#pragma once

#include <coregl/gl_framebuffer.hpp>
#include <coregl/gl_texture.hpp>
#include <scene/Math.hpp>
#include <scene/Camera3D.hpp>
#include <scene/GrassSystemNode.hpp>
#include <scene/TreeSystemNode.hpp>
#include <scene/TerrainLodNode.hpp>
#include <imgui.h>
#include "../EditorPanel.hpp"

// The 3D viewport — the load-bearing panel. Renders the Editor's Scene into
// an offscreen color+depth target (own gl::FrameBuffer/gl::Texture, resized
// to match the ImGui content region each frame) via
// SceneRenderer::draw_view() with a RenderView built from this panel's own
// fly camera — NOT scene.get_active_camera()/renderer.render(), which
// always target the real screen framebuffer (see the RenderView/draw_view
// visibility change in scene/SceneRenderer.hpp — moved from private to
// public for exactly this). The resulting color texture is displayed via
// ImGui::Image(colorTex.GetHandle(), ...).
//
// Also owns: the fly camera's position/yaw/pitch, the current ImGuizmo
// operation (translate/rotate/scale, switched by the toolbar buttons), and
// drives the gizmo itself over Editor::selected().
class ViewportPanel : public EditorPanel
{
public:
    explicit ViewportPanel(Editor* editor);
    ~ViewportPanel() override;

    void OnImGui() override;

private:
    void EnsureTarget(int w, int h);  // (re)allocates m_colorTex/m_depthTex/m_fbo when the panel is resized
    void DrawToolbar();               // select/move/rotate/scale buttons, MDI icons
    void UpdateFlyCamera(float dt);   // WASD + mouse-look (right-drag), orbit (alt+left-drag), pan (middle-drag), zoom (scroll) — Unity/Blender-style, only while hovered/dragging
    // Gizmo itself is inline in OnImGui() (needs the same-frame view/proj
    // matrices already local to that function) — see its own comment on
    // the v1 local-vs-world-transform simplification for nested nodes.

    // Blender/Unity-style axis nav gizmo, drawn as a 2D overlay (ImGui draw
    // list, not gl::Batch — its handle positions are computed on the CPU
    // every frame anyway for click/drag-testing, so drawing straight from
    // that same data avoids a second, GL-projection-matrix-based source of
    // truth). A plain click on a handle snaps the camera to that axis; a
    // drag starting anywhere on the gizmo free-orbits it instead (same feel
    // as the viewport's own Alt+drag), tracked via m_navGizmoActive across
    // frames since a press-then-drag spans more than one. Returns true if
    // the mouse is within its box (callers use this to suppress the main
    // viewport's own click-to-pick underneath it).
    bool DrawNavCube(const Vec3& fwd, const Vec3& up, ImVec2 boxMin, float boxSize);
    bool m_navGizmoActive = false; // this press started on the gizmo — set on press, cleared on release

    gl::FrameBuffer m_fbo;
    gl::Texture m_colorTex;
    gl::Texture m_depthTex;
    int m_targetW = 0, m_targetH = 0; // current allocated size of m_fbo's attachments; 0 until first OnImGui()

    // never added to the Scene tree — just a Camera3D-shaped holder so the
    // fly camera's position/orientation/lens can drive
    // SceneRenderer::draw_shadow_views() each frame (it needs a Camera3D&)
    Camera3D m_shadowCamera;

    // fly camera — plain fields, not a Camera3D scene node: this camera
    // only ever exists for the editor's own eye, never enters the Scene
    Vec3 m_camPos = Vec3(0.f, 3.f, 8.f);
    float m_camYaw = 0.f, m_camPitch = -0.15f;
    float m_camFov = 60.f;
    float m_camSpeed = 6.f;
    bool m_looking = false;  // right mouse button held over the viewport (FPS fly+look)
    bool m_orbiting = false; // alt+left mouse held (Blender/Unity orbit around m_orbitDistance in front of camera)
    bool m_panning = false;  // middle mouse held (pan camera + pivot along its own right/up)
    float m_orbitDistance = 8.f; // distance from camera to the orbit pivot; scroll wheel zoom adjusts this

    int m_gizmoOperation = 0; // ImGuizmo::OPERATION cast to int (TRANSLATE default) — see DrawToolbar/DrawGizmo
    bool m_gizmoWasUsing = false; // last frame's ImGuizmo::IsUsing(), to detect drag-release for undo
    Vec3 m_gizmoDragStartPos, m_gizmoDragStartEuler, m_gizmoDragStartScale; // captured on drag start, for the undo command
    Vec3 m_waypointDragStartLocal; // same idea, for a WayPointNode point drag (see MoveWaypointCommand)

    bool m_showGrid = true;
    bool m_snapEnabled = false;
    float m_snapTranslate = 1.f, m_snapRotateDeg = 15.f, m_snapScale = 0.1f; // ImGuizmo::Manipulate's snap array, picked by m_gizmoOperation

    // top-down orthographic — pan (middle-drag) + zoom (scroll, reusing
    // m_orbitDistance as the ortho half-height) still work, WASD/look/orbit
    // don't (there's no "forward" to fly along when looking straight down)
    bool m_is2D = false;

    // Grass paint stroke — active while LMB is held with Paint Mode on
    // (see Editor::grass_paint_active()) over a selected GrassSystemNode.
    // Ticks are throttled by distance from the last tick (not every frame,
    // or a slow drag floods the same spot with a whole brush's worth of
    // clumps per frame). One CommandStack entry per whole stroke (press to
    // release), not per tick — same "one undo step per drag" shape as the
    // gizmo's TransformCommand.
    bool m_grassStrokeActive = false;
    Vec3 m_grassStrokeLastPos;
    std::vector<GrassSystemNode::Clump> m_grassStrokeBeforeClumps;

    // Tree paint stroke — same shape as the Grass paint stroke above, for
    // a selected TreeSystemNode while Editor::tree_paint_active() is on.
    bool m_treeStrokeActive = false;
    Vec3 m_treeStrokeLastPos;
    std::vector<TreeSystemNode::Tree> m_treeStrokeBeforeTrees;

    // TerrainLod height-paint stroke — applied every frame (no distance
    // throttle, unlike the scatter brushes above), one undo command with
    // the whole heightmap snapshotted before the stroke started.
    bool m_terrainLodStrokeActive = false;
    std::vector<float> m_terrainLodStrokeBeforeHeights;
};
