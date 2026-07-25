#include "ViewportPanel.hpp"
#include "../Editor.hpp"
#include "../Command.hpp"
#include <coregl/gl_renderer.hpp>
#include <imgui.h>
#include <imgui_internal.h> // window->Hidden — skip the render when this panel is a docked-but-inactive tab
#include <ImGuizmo.h>
#include <IconsMaterialDesignIcons.h>
#include <scene/Node3D.hpp>
#include <scene/MeshInstance.hpp>
#include <scene/LensFlareNode.hpp>
#include <scene/BillboardNode.hpp>
#include <scene/WaterNode.hpp>
#include <scene/OceanNode.hpp>
#include <scene/MirrorNode.hpp>
#include <scene/WayPointNode.hpp>
#include <scene/ParticleSystemNode.hpp>
#include <scene/InfiniteTerrainNode.hpp>
#include <scene/SkinnedMeshInstance.hpp>
#include <scene/SkinnedMesh.hpp>
#include <scene/TerrainPagingNode.hpp>
#include <cmath>
#include <algorithm>
#include <cfloat>

namespace
{
void ScreenToRay(const Mat4& view, const Mat4& proj, float px, float py, int w, int h, Vec3& outOrigin,
                 Vec3& outDir)
{
    float nx = 2.f * px / (float)w - 1.f;
    float ny = 1.f - 2.f * py / (float)h;
    Mat4 inv = Mat4::Inverse(proj * view);

    Vec4 nearP = inv * Vec4(nx, ny, -1.f, 1.f);
    Vec4 farP = inv * Vec4(nx, ny, 1.f, 1.f);
    if (fabsf(nearP.w) > 1e-9f) nearP = nearP * (1.f / nearP.w);
    if (fabsf(farP.w) > 1e-9f) farP = farP * (1.f / farP.w);

    outOrigin = Vec3(nearP.x, nearP.y, nearP.z);
    outDir = (Vec3(farP.x, farP.y, farP.z) - outOrigin).normalized();
}

float RaySphereT(const Vec3& origin, const Vec3& dir, const Vec3& center, float radius)
{
    Vec3 oc = origin - center;
    float b = Vec3::Dot(oc, dir);
    float c = Vec3::Dot(oc, oc) - radius * radius;
    float disc = b * b - c;
    if (disc < 0.f) return -1.f;
    float t = -b - sqrtf(disc);
    return t >= 0.f ? t : -1.f;
}

// Finite quad centered at `center`, spanned by (not necessarily world-
// aligned) unit axes axisA/axisB out to halfA/halfB — used for WaterNode/
// OceanNode/MirrorNode, whose extent is a size, not a mesh AABB.
float RayQuadT(const Vec3& origin, const Vec3& dir, const Vec3& center, const Vec3& axisA, const Vec3& axisB,
               float halfA, float halfB)
{
    Vec3 normal = Vec3::Cross(axisA, axisB).normalized();
    float denom = Vec3::Dot(normal, dir);
    if (fabsf(denom) < 1e-6f) return -1.f;
    float t = Vec3::Dot(center - origin, normal) / denom;
    if (t < 0.f) return -1.f;
    Vec3 rel = (origin + dir * t) - center;
    if (fabsf(Vec3::Dot(rel, axisA)) > halfA || fabsf(Vec3::Dot(rel, axisB)) > halfB) return -1.f;
    return t;
}

// bestWaypointIndex (optional, nullptr if the caller doesn't care) is
// written whenever a WayPointNode point wins bestT — lets a single click
// both select the node AND pick the specific point under the cursor in
// one pass, instead of needing a second click once the node is selected.
void PickNodeRec(Node* node, const Vec3& origin, const Vec3& dir, float& bestT, Node*& bestNode,
                 int* bestWaypointIndex = nullptr)
{
    if (MeshInstance* mi = node->as<MeshInstance>())
    {
        if (mi->visible && mi->get_mesh())
        {
            BoundingBox wb = BoundingBox::TransformBoundingBox(mi->get_mesh()->bounds(), mi->get_world_matrix());
            float t = wb.intersects_ray(origin, dir);
            if (t >= 0.f && t < bestT)
            {
                bestT = t;
                bestNode = node;
            }
        }
    }
    else if (SkinnedMeshInstance* sk = node->as<SkinnedMeshInstance>())
    {
        // rest-pose bounds (SkinnedMesh::mesh() is the CPU-side bind-pose
        // geometry — skinning happens GPU-side via the bone palette, so
        // this doesn't track the live animated pose) — an approximation,
        // but far better sized than a fixed locator sphere across wildly
        // different character scales
        if (sk->visible && sk->get_mesh())
        {
            BoundingBox wb = BoundingBox::TransformBoundingBox(sk->get_mesh()->mesh().bounds(), sk->get_world_matrix());
            float t = wb.intersects_ray(origin, dir);
            if (t >= 0.f && t < bestT)
            {
                bestT = t;
                bestNode = node;
            }
        }
    }
    // Nodes with no mesh of their own still need to be click-selectable —
    // each gets a pick volume roughly matching its visual footprint
    // (a small sphere for point-like nodes, a proper oriented quad for
    // planar ones) instead of being Hierarchy-only forever.
    else if (LensFlareNode* lf = node->as<LensFlareNode>())
    {
        if (lf->visible)
        {
            float t = RaySphereT(origin, dir, lf->get_global_position(), 0.5f);
            if (t >= 0.f && t < bestT)
            {
                bestT = t;
                bestNode = node;
            }
        }
    }
    else if (BillboardNode* bb = node->as<BillboardNode>())
    {
        if (bb->visible)
        {
            Vec2 size = bb->get_size();
            float radius = std::max(0.15f, std::max(size.x, size.y) * 0.5f);
            float t = RaySphereT(origin, dir, bb->get_global_position(), radius);
            if (t >= 0.f && t < bestT)
            {
                bestT = t;
                bestNode = node;
            }
        }
    }
    else if (WaterNode* w = node->as<WaterNode>()) // matches OceanNode too (is-a WaterNode)
    {
        if (w->visible)
        {
            float half = w->get_size();
            float t = RayQuadT(origin, dir, w->get_global_position(), Vec3(1.f, 0.f, 0.f), Vec3(0.f, 0.f, 1.f),
                               half, half);
            if (t >= 0.f && t < bestT)
            {
                bestT = t;
                bestNode = node;
            }
        }
    }
    else if (MirrorNode* m = node->as<MirrorNode>())
    {
        if (m->visible)
        {
            Mat4 rot(m->get_global_rotation());
            Vec3 axisA = (rot * Vec3(1.f, 0.f, 0.f)).normalized();
            Vec3 axisB = (rot * Vec3(0.f, 0.f, 1.f)).normalized();
            float half = m->get_size();
            float t = RayQuadT(origin, dir, m->plane_point(), axisA, axisB, half, half);
            if (t >= 0.f && t < bestT)
            {
                bestT = t;
                bestNode = node;
            }
        }
    }
    else if (GrassSystemNode* g = node->as<GrassSystemNode>())
    {
        // its own transform is a pure locator (see the GrassSystemNode
        // gotcha in CLAUDE.md) — the pick sphere sits there too, matching
        // what the translate gizmo actually moves
        if (g->visible)
        {
            float t = RaySphereT(origin, dir, g->get_global_position(), 0.4f);
            if (t >= 0.f && t < bestT)
            {
                bestT = t;
                bestNode = node;
            }
        }
    }
    else if (ParticleSystemNode* ps = node->as<ParticleSystemNode>())
    {
        // no mesh AABB of its own (billboards are baked at simulate time,
        // not tied to a fixed footprint) — same locator-sphere convention
        // as GrassSystemNode above
        if (ps->visible)
        {
            float t = RaySphereT(origin, dir, ps->get_global_position(), 0.35f);
            if (t >= 0.f && t < bestT)
            {
                bestT = t;
                bestNode = node;
            }
        }
    }
    else if (TreeSystemNode* ts = node->as<TreeSystemNode>())
    {
        // no model matrix applied at draw time either (see draw_trees(),
        // same shape as GrassSystemNode) — its own transform is a pure
        // locator, so the pick sphere sits there too
        if (ts->visible)
        {
            float t = RaySphereT(origin, dir, ts->get_global_position(), 0.5f);
            if (t >= 0.f && t < bestT)
            {
                bestT = t;
                bestNode = node;
            }
        }
    }
    else if (InfiniteTerrainNode* inf = node->as<InfiniteTerrainNode>())
    {
        // Node3D with no mesh of its own (patches are separately-pickable
        // child MeshInstances) — locator sphere so the node itself is
        // still selectable even when no patch happens to be near the
        // cursor, same convention as Grass/Tree/Particle above
        if (inf->visible)
        {
            float t = RaySphereT(origin, dir, inf->get_global_position(), 0.6f);
            if (t >= 0.f && t < bestT)
            {
                bestT = t;
                bestNode = node;
            }
        }
    }
    else if (TerrainPagingNode* paging = node->as<TerrainPagingNode>())
    {
        // same reasoning as InfiniteTerrainNode above — its pages are
        // separately-pickable child MeshInstances (non-splat mode) or
        // drawn directly by the renderer (splat mode), either way the
        // node itself has no mesh of its own
        if (paging->visible)
        {
            float t = RaySphereT(origin, dir, paging->get_global_position(), 0.6f);
            if (t >= 0.f && t < bestT)
            {
                bestT = t;
                bestNode = node;
            }
        }
    }
    else if (WayPointNode* wp = node->as<WayPointNode>())
    {
        if (wp->visible)
        {
            const std::vector<Vec3>& points = wp->points();
            Mat4 worldM = wp->get_world_matrix();
            for (size_t i = 0; i < points.size(); ++i)
            {
                Vec4 wp4 = worldM * Vec4(points[i], 1.f);
                float t = RaySphereT(origin, dir, Vec3(wp4.x, wp4.y, wp4.z), 0.25f);
                if (t >= 0.f && t < bestT)
                {
                    bestT = t;
                    bestNode = node;
                    if (bestWaypointIndex) *bestWaypointIndex = (int)i;
                }
            }
        }
    }
    for (Node* child : node->get_children())
        PickNodeRec(child, origin, dir, bestT, bestNode, bestWaypointIndex);
}
} // namespace

// Undoable node transform edit — raised once per gizmo drag (on release,
// not per-frame: dragging the gizmo for 40 frames should be ONE undo step,
// not 40). Declared here, next to the panel that raises it, per the plan's
// "one command struct per mutation kind, next to its panel" rule.
struct TransformCommand : EditorCommand
{
    Node3D* node;
    Vec3 beforePos, beforeEuler, beforeScale;
    Vec3 afterPos, afterEuler, afterScale;

    void Apply(const Vec3& pos, const Vec3& euler, const Vec3& scale)
    {
        node->set_position(pos);
        node->set_euler(euler);
        node->set_scale(scale);
    }
    void Do() override { Apply(afterPos, afterEuler, afterScale); }
    void Undo() override { Apply(beforePos, beforeEuler, beforeScale); }
};

// Undoable WayPointNode point move — one command per whole gizmo drag,
// same shape as TransformCommand above (positions are LOCAL, matching
// WayPointNode::move_point()'s own convention).
struct MoveWaypointCommand : EditorCommand
{
    WayPointNode* node;
    int index;
    Vec3 beforeLocal, afterLocal;

    void Do() override { node->move_point(index, afterLocal); }
    void Undo() override { node->move_point(index, beforeLocal); }
};

// Undoable grass paint stroke — one command per whole press-to-release
// drag (not per brush tick), same shape as TransformCommand above.
struct PaintGrassCommand : EditorCommand
{
    GrassSystemNode* node;
    std::vector<GrassSystemNode::Clump> before, after;

    void Do() override
    {
        node->set_clumps(after);
        node->build();
    }
    void Undo() override
    {
        node->set_clumps(before);
        node->build();
    }
};

// Undoable tree paint stroke — same shape as PaintGrassCommand above.
struct PaintTreeCommand : EditorCommand
{
    TreeSystemNode* node;
    std::vector<TreeSystemNode::Tree> before, after;

    void Do() override
    {
        node->set_trees(after);
        node->build();
    }
    void Undo() override
    {
        node->set_trees(before);
        node->build();
    }
};

// Undoable TerrainLod height-paint stroke — whole-heightmap snapshot
// before/after (see TerrainLodNode::height_data()), same "one command per
// drag" shape as PaintGrassCommand/PaintTreeCommand above. Coarser than a
// clump/tree list, but simplest correct undo for freeform height edits.
struct PaintTerrainLodCommand : EditorCommand
{
    TerrainLodNode* node;
    std::vector<float> before, after;

    void Do() override { node->set_height_data(after); }
    void Undo() override { node->set_height_data(before); }
};

// Same ray-vs-scene hit test Shift+Click uses to move the 3D cursor (mesh
// AABB, or the y=0 ground plane if nothing's there) — factored out so the
// grass brush can share it instead of re-deriving its own ground-pick math.
Vec3 RaycastWorldHit(Scene& scene, const Vec3& rayOrigin, const Vec3& rayDir)
{
    float bestT = FLT_MAX;
    Node* bestNode = nullptr;
    PickNodeRec(&scene.root(), rayOrigin, rayDir, bestT, bestNode);

    if (bestNode) return rayOrigin + rayDir * bestT;
    if (fabsf(rayDir.y) > 1e-6f && -rayOrigin.y / rayDir.y > 0.f)
        return rayOrigin + rayDir * (-rayOrigin.y / rayDir.y);
    return rayOrigin + rayDir * 10.f; // looking away from the ground plane — just drop it out ahead
}

ViewportPanel::ViewportPanel(Editor* editor) : EditorPanel("Viewport", editor)
{
    // DEPTH24 to match SceneRenderer's m_hdrDepth format — the post-process
    // path blits depth from there into this target, and glBlitFramebuffer
    // requires matching depth formats or it silently no-ops
    m_depthTex.LoadDepth(1, 1, gl::TextureFormat::DEPTH24);
    m_colorTex.Load2D(nullptr, 1, 1, gl::TextureFormat::RGBA8);
    m_fbo.AttachTexture(m_colorTex, gl::Attachment::COLOR0);
    m_fbo.AttachTexture(m_depthTex, gl::Attachment::DEPTH);
    gl::Renderer::BindScreen(); // AttachTexture leaves m_fbo bound — don't leak that into the caller
}

ViewportPanel::~ViewportPanel() = default;

void ViewportPanel::EnsureTarget(int w, int h)
{
    if (w == m_targetW && h == m_targetH) return;
    if (w <= 0 || h <= 0) return;
    m_targetW = w;
    m_targetH = h;
    m_colorTex.Load2D(nullptr, w, h, gl::TextureFormat::RGBA8);
    m_depthTex.LoadDepth(w, h, gl::TextureFormat::DEPTH24);
    m_fbo.AttachTexture(m_colorTex, gl::Attachment::COLOR0);
    m_fbo.AttachTexture(m_depthTex, gl::Attachment::DEPTH);
}

void ViewportPanel::DrawToolbar()
{
    bool isTranslate = m_gizmoOperation == ImGuizmo::TRANSLATE;
    bool isRotate = m_gizmoOperation == ImGuizmo::ROTATE;
    bool isScale = m_gizmoOperation == ImGuizmo::SCALE;

    if (ImGui::Button(ICON_MDI_CURSOR_DEFAULT)) m_gizmoOperation = -1; // -1 = no gizmo, plain select
    ImGui::SameLine();
    if (isTranslate) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::Button(ICON_MDI_ARROW_ALL)) m_gizmoOperation = ImGuizmo::TRANSLATE;
    if (isTranslate) ImGui::PopStyleColor();
    ImGui::SameLine();
    if (isRotate) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::Button(ICON_MDI_ROTATE_ORBIT)) m_gizmoOperation = ImGuizmo::ROTATE;
    if (isRotate) ImGui::PopStyleColor();
    ImGui::SameLine();
    if (isScale) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::Button(ICON_MDI_ARROW_EXPAND_ALL)) m_gizmoOperation = ImGuizmo::SCALE;
    if (isScale) ImGui::PopStyleColor();
    ImGui::SameLine();

    bool snapWasOn = m_snapEnabled;
    if (snapWasOn) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::Button(ICON_MDI_MAGNET)) m_snapEnabled = !m_snapEnabled;
    if (snapWasOn) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Snap");
    ImGui::SameLine();

    bool gridWasOn = m_showGrid;
    if (gridWasOn) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    if (ImGui::Button(ICON_MDI_GRID)) m_showGrid = !m_showGrid;
    if (gridWasOn) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Grid");
    ImGui::SameLine();

    if (ImGui::Button(m_is2D ? "2D" : "3D")) m_is2D = !m_is2D;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Toggle 2D/3D view");

    ImGui::Separator();
}

void ViewportPanel::UpdateFlyCamera(float dt)
{
    ImGuiIO& io = ImGui::GetIO();
    bool hovered = ImGui::IsWindowHovered();

    // current pivot BEFORE this frame's rotation/move — used by orbit to
    // recompute m_camPos after yaw/pitch changes, so it stays the anchor
    // orbit is turning around instead of the camera itself
    Vec3 fwdBefore(sinf(m_camYaw) * cosf(m_camPitch), sinf(m_camPitch), -cosf(m_camYaw) * cosf(m_camPitch));
    Vec3 pivot = m_camPos + fwdBefore * m_orbitDistance;

    if (hovered && !m_is2D && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) m_looking = true;
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Right)) m_looking = false;

    if (hovered && !m_is2D && io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_orbiting = true;
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) m_orbiting = false;

    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) m_panning = true;
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Middle)) m_panning = false;

    if (m_looking || m_orbiting)
    {
        m_camYaw -= io.MouseDelta.x * 0.005f;
        m_camPitch -= io.MouseDelta.y * 0.005f;
        if (m_camPitch > 1.5f) m_camPitch = 1.5f;
        if (m_camPitch < -1.5f) m_camPitch = -1.5f;
    }

    Vec3 fwd(sinf(m_camYaw) * cosf(m_camPitch), sinf(m_camPitch), -cosf(m_camYaw) * cosf(m_camPitch));
    Vec3 right(cosf(m_camYaw), 0.f, sinf(m_camYaw));
    Vec3 up(0.f, 1.f, 0.f);

    if (m_orbiting)
    {
        // keep the pivot fixed, swing the camera around it to the new fwd
        m_camPos = pivot - fwd * m_orbitDistance;
    }

    if (hovered && m_panning)
    {
        // screen-space drag -> world pan along the camera's own right/up,
        // scaled by orbit distance so it feels consistent at any zoom level
        float panScale = m_orbitDistance * 0.001f;
        m_camPos -= right * (io.MouseDelta.x * panScale);
        m_camPos += up * (io.MouseDelta.y * panScale);
    }

    if (hovered && io.MouseWheel != 0.f)
    {
        // scroll = dolly the camera itself along fwd, not just the pivot
        // distance — matches Unity's SceneView (scroll moves the eye)
        float zoomSpeed = m_orbitDistance * 0.15f;
        m_camPos += fwd * (io.MouseWheel * zoomSpeed);
        m_orbitDistance -= io.MouseWheel * zoomSpeed;
        if (m_orbitDistance < 0.1f) m_orbitDistance = 0.1f;
    }

    if (!hovered && !m_looking) return; // don't eat WASD from other panels (e.g. text fields) when not focused

    float speed = m_camSpeed * (ImGui::IsKeyDown(ImGuiKey_LeftShift) ? 3.f : 1.f) * dt;

    if (m_looking)
    {
        if (ImGui::IsKeyDown(ImGuiKey_W)) m_camPos += fwd * speed;
        if (ImGui::IsKeyDown(ImGuiKey_S)) m_camPos -= fwd * speed;
        if (ImGui::IsKeyDown(ImGuiKey_A)) m_camPos -= right * speed;
        if (ImGui::IsKeyDown(ImGuiKey_D)) m_camPos += right * speed;
        if (ImGui::IsKeyDown(ImGuiKey_E)) m_camPos.y += speed;
        if (ImGui::IsKeyDown(ImGuiKey_Q)) m_camPos.y -= speed;
    }
}

bool ViewportPanel::DrawNavCube(const Vec3& fwd, const Vec3& up, ImVec2 boxMin, float boxSize)
{
    // Unity-style axis gizmo: a line from the center out to a filled disc
    // per positive axis, a smaller hollow disc (no line) per negative axis
    // — not a solid shaded cube (tried that first; wrong look entirely).
    struct Axis
    {
        Vec3 dir;
        gl::u8 r, g, b;
        bool positive;
    };
    static const Axis kAxes[6] = {
        {Vec3(1.f, 0.f, 0.f), 210, 70, 70, true},    // +X red
        {Vec3(-1.f, 0.f, 0.f), 210, 70, 70, false},  // -X red (hollow)
        {Vec3(0.f, 1.f, 0.f), 70, 190, 70, true},    // +Y green
        {Vec3(0.f, -1.f, 0.f), 70, 190, 70, false},  // -Y green (hollow)
        {Vec3(0.f, 0.f, 1.f), 70, 100, 220, true},   // +Z blue
        {Vec3(0.f, 0.f, -1.f), 70, 100, 220, false}, // -Z blue (hollow)
    };

    ImVec2 center(boxMin.x + boxSize * 0.5f, boxMin.y + boxSize * 0.5f);
    float armLen = boxSize * 0.36f;
    float bigR = boxSize * 0.14f, smallR = boxSize * 0.09f;

    // rotation-only view matrix (eye at origin -> zero translation) — the
    // SAME matrix drives both where each handle is drawn and, below,
    // whether a click lands on it, so the two can never drift out of sync
    Mat4 rot = Mat4::LookAt(Vec3(0.f, 0.f, 0.f), fwd, up);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGuiIO& io = ImGui::GetIO();
    bool mouseOver = io.MousePos.x >= boxMin.x && io.MousePos.x <= boxMin.x + boxSize &&
                     io.MousePos.y >= boxMin.y && io.MousePos.y <= boxMin.y + boxSize;

    if (mouseOver && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_navGizmoActive = true;

    // a real drag free-orbits (same feel/formula as the viewport's own
    // Alt+drag orbit) instead of snapping — checked every frame the button
    // stays down, not just once, so the camera keeps following the mouse
    bool dragging = m_navGizmoActive && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.f);
    if (dragging)
    {
        Vec3 pivot = m_camPos + fwd * m_orbitDistance;
        m_camYaw -= io.MouseDelta.x * 0.005f;
        m_camPitch -= io.MouseDelta.y * 0.005f;
        if (m_camPitch > 1.5f) m_camPitch = 1.5f;
        if (m_camPitch < -1.5f) m_camPitch = -1.5f;
        Vec3 draggedFwd(sinf(m_camYaw) * cosf(m_camPitch), sinf(m_camPitch), -cosf(m_camYaw) * cosf(m_camPitch));
        m_camPos = pivot - draggedFwd * m_orbitDistance;
    }

    // only a plain click-and-release with no drag in between snaps to an
    // axis — checked at RELEASE (not press) so a press that turns into a
    // drag never also fires a snap
    bool clicked = m_navGizmoActive && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                   !ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.f);
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) m_navGizmoActive = false;

    // project once, sort back-to-front by view-space depth so the nearer
    // handles draw (and get picked) over farther ones where they'd overlap
    struct Projected
    {
        ImVec2 pos;
        float depth;
        int axisIndex;
    };
    Projected proj[6];
    for (int i = 0; i < 6; ++i)
    {
        Vec4 v = rot * Vec4(kAxes[i].dir, 1.f);
        proj[i].pos = ImVec2(center.x + v.x * armLen, center.y - v.y * armLen);
        proj[i].depth = v.z;
        proj[i].axisIndex = i;
    }
    std::sort(proj, proj + 6, [](const Projected& a, const Projected& b) { return a.depth < b.depth; });

    int clickedAxis = -1;
    for (int i = 0; i < 6; ++i)
    {
        const Axis& ax = kAxes[proj[i].axisIndex];
        float r = ax.positive ? bigR : smallR;
        ImU32 col = IM_COL32(ax.r, ax.g, ax.b, 255);

        if (ax.positive) dl->AddLine(center, proj[i].pos, IM_COL32(180, 180, 180, 160), 1.5f);

        if (ax.positive)
        {
            dl->AddCircleFilled(proj[i].pos, r, col, 16);
        }
        else
        {
            dl->AddCircleFilled(proj[i].pos, r, IM_COL32(35, 35, 35, 220), 16);
            dl->AddCircle(proj[i].pos, r, col, 16, 1.5f);
        }

        float dx = io.MousePos.x - proj[i].pos.x, dy = io.MousePos.y - proj[i].pos.y;
        // later iterations are nearer to the camera (sorted back-to-front
        // above) — a later match overwriting an earlier one is exactly
        // "the front-most handle wins" for any overlap
        if (clicked && dx * dx + dy * dy <= r * r) clickedAxis = proj[i].axisIndex;
    }

    if (clickedAxis >= 0)
    {
        // same orbit-pivot model UpdateFlyCamera's own alt-drag orbit uses
        // — swing to the new angle around whatever point the camera is
        // currently focused on, at the same distance, instead of jumping
        // to some unrelated fixed position
        Vec3 pivot = m_camPos + fwd * m_orbitDistance;
        Vec3 n = kAxes[clickedAxis].dir;
        if (fabsf(n.y) > 0.5f)
        {
            // top/bottom: perspective + a hardcoded world-up LookAt both
            // degenerate at fwd exactly parallel to up — stop just short,
            // same clamp UpdateFlyCamera already enforces on manual orbit
            m_camPitch = n.y > 0.f ? -1.5f : 1.5f;
            m_camYaw = 0.f;
        }
        else
        {
            m_camPitch = 0.f;
            m_camYaw = atan2f(-n.x, n.z);
        }
        Vec3 newFwd(sinf(m_camYaw) * cosf(m_camPitch), sinf(m_camPitch), -cosf(m_camYaw) * cosf(m_camPitch));
        m_camPos = pivot - newFwd * m_orbitDistance;
    }

    // m_navGizmoActive too, not just this frame's hover — once a drag
    // starts on the gizmo the mouse routinely moves outside its small box,
    // and the main viewport's own orbit/click-to-pick must stay suppressed
    // for the rest of that same drag, not just while still hovering it
    return mouseOver || m_navGizmoActive;
}

void ViewportPanel::OnImGui()
{
    if (!ImGui::Begin(m_name.c_str(), &m_active))
    {
        ImGui::End();
        return;
    }

    // Begin() still returns true for a docked tab that isn't the one on top
    // (only its title bar exists) — without this check this panel's full
    // scene + shadow + post-process render ran every frame even while the
    // Game tab was the one actually showing, silently doubling GPU cost
    if (ImGui::GetCurrentWindow()->Hidden)
    {
        ImGui::End();
        return;
    }

    DrawToolbar();

    ImVec2 avail = ImGui::GetContentRegionAvail();
    int w = (int)avail.x, h = (int)avail.y;
    if (w > 0 && h > 0)
    {
        EnsureTarget(w, h);

        UpdateFlyCamera(ImGui::GetIO().DeltaTime);

        Vec3 fwd, up;
        Mat4 view, proj;
        if (m_is2D)
        {
            // straight down, "north" (-Z) pinned to screen-up — a regular
            // LookAt/Perspective pair degenerates here (fwd parallel to the
            // default up vector), hence the explicit up and an ortho proj
            fwd = Vec3(0.f, -1.f, 0.f);
            up = Vec3(0.f, 0.f, -1.f);
            view = Mat4::LookAt(m_camPos, m_camPos + fwd, up);
            float halfH = m_orbitDistance, halfW = halfH * (float)w / (float)h;
            proj = Mat4::Ortho(-halfW, halfW, -halfH, halfH, 0.05f, 1000.f);
        }
        else
        {
            fwd = Vec3(sinf(m_camYaw) * cosf(m_camPitch), sinf(m_camPitch), -cosf(m_camYaw) * cosf(m_camPitch));
            up = Vec3(0.f, 1.f, 0.f);
            view = Mat4::LookAt(m_camPos, m_camPos + fwd, up);
            // Mat4::Perspective takes fovY in DEGREES (does its own Pi/360
            // conversion internally, see Math.hpp) — m_camFov already is one.
            proj = Mat4::Perspective((double)m_camFov, (double)w / (double)h, 0.05, 1000.0);
        }

        m_shadowCamera.set_position(m_camPos);
        m_shadowCamera.look_at(m_camPos + fwd, up);
        m_shadowCamera.set_perspective(m_camFov, 0.05f, 1000.f);
        m_shadowCamera.set_aspect((float)w / (float)h);
        m_editor->renderer().update_terrain_cameras(m_editor->scene(), m_camPos, fwd, m_camFov, h);
        m_editor->renderer().update_skinned_meshes(m_editor->scene());
        m_editor->renderer().draw_shadow_views(m_editor->scene(), &m_shadowCamera);
        m_editor->renderer().update_lights(m_editor->scene());
        m_editor->renderer().capture_water_and_mirrors(m_editor->scene(), view, proj, m_camPos, m_shadowCamera,
                                                        w, h);

        SceneRenderer::RenderView rv;
        rv.view = view;
        rv.proj = proj;
        rv.target = &m_fbo;
        rv.w = w;
        rv.h = h;
        rv.cam_pos = m_camPos;
        m_editor->renderer().draw_view_post(m_editor->scene(), rv);
        m_editor->renderer().draw_scene_effects(m_editor->scene(), view, proj, m_camPos, m_shadowCamera);
        m_editor->renderer().update_lensflares(m_editor->scene(), m_shadowCamera);

        Vec3 camRight = Vec3::Cross(fwd, up).normalized();

        if (m_showGrid) m_editor->renderer().draw_grid(proj * view);
        m_editor->renderer().draw_light_gizmos(proj * view, camRight, up);
        // fixed radius reads as a barely-visible speck at typical 2D ortho
        // zoom levels (tuned for a close-up 3D perspective view instead) —
        // scale by m_orbitDistance, the same "how zoomed out are we" signal
        // already used for the 2D ortho half-height and pan/zoom speeds
        float cursorRadius = m_is2D ? std::min(m_orbitDistance * 0.03f, 2.f) : 0.2f;

        // project the cursor to screen space to see if the mouse is near
        // it — GetCursorScreenPos() here is the image's own top-left
        // (same value ImGui::Image() below will report via
        // GetItemRectMin(), just read a little early since this whole
        // block runs before that call)
        float cursorHoverAlpha = 0.f;
        {
            Vec4 clip = (proj * view) * Vec4(m_editor->cursor_pos(), 1.f);
            if (clip.w > 1e-4f)
            {
                Vec2 ndc(clip.x / clip.w, clip.y / clip.w);
                ImVec2 imgPosNow = ImGui::GetCursorScreenPos();
                ImVec2 screenPos(imgPosNow.x + (ndc.x * 0.5f + 0.5f) * (float)w,
                                 imgPosNow.y + (1.f - (ndc.y * 0.5f + 0.5f)) * (float)h);
                ImVec2 mouse = ImGui::GetMousePos();
                float dx = mouse.x - screenPos.x, dy = mouse.y - screenPos.y;
                float dist = sqrtf(dx * dx + dy * dy);
                // fades in over a 25px band starting 10px out from the
                // cursor's own drawn radius-ish screen size — close enough
                // without needing the exact projected radius in pixels
                const float innerPx = 14.f, falloffPx = 25.f;
                cursorHoverAlpha = 1.f - (dist - innerPx) / falloffPx;
                if (cursorHoverAlpha < 0.f) cursorHoverAlpha = 0.f;
                if (cursorHoverAlpha > 1.f) cursorHoverAlpha = 1.f;
            }
        }
        m_editor->renderer().draw_cursor3d(proj * view, m_editor->cursor_pos(), camRight, up, cursorRadius,
                                           cursorHoverAlpha);

        if (Node* selNodeForBounds = m_editor->selected())
        {
            if (MeshInstance* mi = selNodeForBounds->as<MeshInstance>())
            {
                if (mi->get_mesh())
                {
                    BoundingBox wb = BoundingBox::TransformBoundingBox(mi->get_mesh()->bounds(), mi->get_world_matrix());
                    m_editor->renderer().draw_wire_box(proj * view, wb.center(), (wb.max - wb.min) * 0.5f);

                    // Inspector's Surfaces list picks one submesh at a time —
                    // highlight just that surface's own bounds in a
                    // different color so it's obvious which one is selected
                    int surfIdx = m_editor->selected_surface();
                    const std::vector<Surface>& surfaces = mi->get_mesh()->surfaces();
                    if (surfIdx >= 0 && surfIdx < (int)surfaces.size())
                    {
                        BoundingBox sb = BoundingBox::TransformBoundingBox(surfaces[surfIdx].bounds, mi->get_world_matrix());
                        m_editor->renderer().draw_wire_box(proj * view, sb.center(), (sb.max - sb.min) * 0.5f, 255,
                                                           220, 0);
                    }
                }
            }
            else if (SkinnedMeshInstance* skForBounds = selNodeForBounds->as<SkinnedMeshInstance>())
            {
                if (skForBounds->get_mesh())
                {
                    BoundingBox wb = BoundingBox::TransformBoundingBox(skForBounds->get_mesh()->mesh().bounds(),
                                                                       skForBounds->get_world_matrix());
                    m_editor->renderer().draw_wire_box(proj * view, wb.center(), (wb.max - wb.min) * 0.5f);
                }
            }
            else if (Camera3D* cam = selNodeForBounds->as<Camera3D>())
            {
                m_editor->renderer().draw_camera_frustum(proj * view, cam->get_world_matrix(), cam->get_fov(),
                                                         cam->get_aspect(), cam->get_near(), cam->get_far());
            }
            else if (LensFlareNode* lf = selNodeForBounds->as<LensFlareNode>())
            {
                m_editor->renderer().draw_wire_box(proj * view, lf->get_global_position(), Vec3(0.3f, 0.3f, 0.3f));
            }
            else if (BillboardNode* bb = selNodeForBounds->as<BillboardNode>())
            {
                Vec2 size = bb->get_size();
                Mat4 rot(bb->get_global_rotation());
                m_editor->renderer().draw_wire_quad(proj * view, bb->get_global_position(),
                                                    rot * Vec3(1.f, 0.f, 0.f), rot * Vec3(0.f, 1.f, 0.f),
                                                    size.x * 0.5f, size.y * 0.5f);
            }
            else if (WaterNode* wt = selNodeForBounds->as<WaterNode>()) // matches OceanNode too
            {
                float half = wt->get_size();
                m_editor->renderer().draw_wire_quad(proj * view, wt->get_global_position(), Vec3(1.f, 0.f, 0.f),
                                                    Vec3(0.f, 0.f, 1.f), half, half);
            }
            else if (MirrorNode* mr = selNodeForBounds->as<MirrorNode>())
            {
                Mat4 rot(mr->get_global_rotation());
                float half = mr->get_size();
                m_editor->renderer().draw_wire_quad(proj * view, mr->plane_point(), rot * Vec3(1.f, 0.f, 0.f),
                                                    rot * Vec3(0.f, 0.f, 1.f), half, half);
            }
            else if (GrassSystemNode* gs = selNodeForBounds->as<GrassSystemNode>())
            {
                m_editor->renderer().draw_wire_box(proj * view, gs->get_global_position(), Vec3(0.4f, 0.4f, 0.4f),
                                                   80, 220, 100);
            }
            else if (ParticleSystemNode* psForBounds = selNodeForBounds->as<ParticleSystemNode>())
            {
                m_editor->renderer().draw_wire_box(proj * view, psForBounds->get_global_position(),
                                                   Vec3(0.35f, 0.35f, 0.35f), 255, 160, 60);
            }
            else if (TreeSystemNode* tsForBounds = selNodeForBounds->as<TreeSystemNode>())
            {
                m_editor->renderer().draw_wire_box(proj * view, tsForBounds->get_global_position(),
                                                   Vec3(0.5f, 0.5f, 0.5f), 60, 160, 60);
            }
            else if (InfiniteTerrainNode* infForBounds = selNodeForBounds->as<InfiniteTerrainNode>())
            {
                m_editor->renderer().draw_wire_box(proj * view, infForBounds->get_global_position(),
                                                   Vec3(0.6f, 0.6f, 0.6f), 120, 180, 220);
            }
            else if (TerrainPagingNode* pagingForBounds = selNodeForBounds->as<TerrainPagingNode>())
            {
                m_editor->renderer().draw_wire_box(proj * view, pagingForBounds->get_global_position(),
                                                   Vec3(0.6f, 0.6f, 0.6f), 220, 180, 120);
            }
            else if (WayPointNode* wpForBounds = selNodeForBounds->as<WayPointNode>())
            {
                Mat4 worldM = wpForBounds->get_world_matrix();
                std::vector<Vec3> worldPts;
                for (const Vec3& p : wpForBounds->points())
                {
                    Vec4 wp4 = worldM * Vec4(p, 1.f);
                    worldPts.push_back(Vec3(wp4.x, wp4.y, wp4.z));
                }
                m_editor->renderer().draw_waypoint_path(proj * view, worldPts, wpForBounds->closed,
                                                        m_editor->selected_waypoint());
            }
        }

        // draw_view() leaves m_fbo bound (it's normally one of several
        // views render() chains before a final target=nullptr main view
        // rebinds the screen — this panel's call is the only one, so
        // nothing else does that rebind). Without this, every panel drawn
        // after this one — including ImGui's own dockspace/backend render
        // at the end of the frame — would render into this offscreen FBO
        // instead of the real screen, which is exactly "window opens but
        // shows nothing" (everything WAS rendering, just never to what got
        // swapped to the display).
        gl::Renderer::BindScreen();
        int windowW, windowH;
        SDL_GL_GetDrawableSize(SDL_GL_GetCurrentWindow(), &windowW, &windowH);
        gl::Renderer::Viewport(0, 0, windowW, windowH);

        ImGui::Image((ImTextureID)(intptr_t)m_colorTex.GetHandle(), avail, ImVec2(0, 1), ImVec2(1, 0));
        bool imageHovered = ImGui::IsItemHovered();

        // FPS overlay, top-right corner of the image — ImGui's own rolling
        // average (io.Framerate), not a per-frame 1/dt (too jittery to read)
        {
            ImVec2 imgTopLeft = ImGui::GetItemRectMin();
            char fpsText[32];
            snprintf(fpsText, sizeof(fpsText), "%.0f FPS", ImGui::GetIO().Framerate);
            ImVec2 textSize = ImGui::CalcTextSize(fpsText);
            ImVec2 pos(imgTopLeft.x + avail.x - textSize.x - 8.f, imgTopLeft.y + 4.f);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddText(ImVec2(pos.x + 1, pos.y + 1), IM_COL32(0, 0, 0, 200), fpsText);
            dl->AddText(pos, IM_COL32(255, 255, 255, 255), fpsText);
        }

        // nav cube, top-right (left of the FPS text's usual reading spot,
        // dropped a bit lower to give it room) — 2D-only skip: nothing for
        // an axis-orientation cube to show while already looking straight
        // down with no meaningful "forward"
        bool overNavCube = false;
        if (!m_is2D)
        {
            ImVec2 imgTopLeft = ImGui::GetItemRectMin();
            float navSize = 64.f;
            ImVec2 navMin(imgTopLeft.x + avail.x - navSize - 10.f, imgTopLeft.y + 28.f);
            overNavCube = DrawNavCube(fwd, up, navMin, navSize);
        }

        // gizmo overlay, drawn over the image we just placed
        ImGuizmo::SetDrawlist();
        ImVec2 imgPos = ImGui::GetItemRectMin();
        ImGuizmo::SetRect(imgPos.x, imgPos.y, avail.x, avail.y);

        Node* selNode = m_editor->selected();
        // A WayPointNode with a point selected (see Editor::selected_waypoint())
        // gets the gizmo attached to THAT POINT's world position instead of
        // the node's own transform — dragging moves just the point. No
        // point selected falls through to the normal whole-node gizmo below.
        WayPointNode* selWp = selNode ? selNode->as<WayPointNode>() : nullptr;
        int wpIndex = m_editor->selected_waypoint();
        bool editingWaypoint = selWp && wpIndex >= 0 && wpIndex < (int)selWp->points().size();

        Node3D* sel = (!editingWaypoint && m_gizmoOperation >= 0 && selNode) ? selNode->as<Node3D>() : nullptr;
        if (editingWaypoint && m_gizmoOperation == ImGuizmo::TRANSLATE) // a point has no rotation/scale of its own
        {
            Mat4 nodeWorld = selWp->get_world_matrix();
            Vec3 localPos = selWp->points()[wpIndex];
            Vec4 worldPos4 = nodeWorld * Vec4(localPos, 1.f);
            Mat4 pointWorld = Mat4::Translate(Vec3(worldPos4.x, worldPos4.y, worldPos4.z));

            float snapValues[3] = {m_snapTranslate, m_snapTranslate, m_snapTranslate};
            bool changed = ImGuizmo::Manipulate(view.x, proj.x, ImGuizmo::TRANSLATE, ImGuizmo::WORLD, pointWorld.x,
                                                nullptr, m_snapEnabled ? snapValues : nullptr);
            bool using_now = ImGuizmo::IsUsing();
            if (using_now && !m_gizmoWasUsing) m_waypointDragStartLocal = localPos;
            if (changed)
            {
                float t[3], r[3], s[3];
                ImGuizmo::DecomposeMatrixToComponents(pointWorld.x, t, r, s);
                Vec4 newLocal4 = Mat4::Inverse(nodeWorld) * Vec4(t[0], t[1], t[2], 1.f);
                selWp->move_point(wpIndex, Vec3(newLocal4.x, newLocal4.y, newLocal4.z));
            }
            if (!using_now && m_gizmoWasUsing)
            {
                MoveWaypointCommand* cmd = new MoveWaypointCommand();
                cmd->node = selWp;
                cmd->index = wpIndex;
                cmd->beforeLocal = m_waypointDragStartLocal;
                cmd->afterLocal = selWp->points()[wpIndex];
                // already applied live during the drag — record without re-applying
                m_editor->commands().Execute(cmd);
            }
            m_gizmoWasUsing = using_now;
        }
        else if (sel)
        {
            // ImGuizmo::Manipulate operates in WORLD space regardless of
            // nesting — always correct to feed it. What needs care is
            // converting the result back to the node's LOCAL
            // position/euler/scale (what set_position/set_euler/set_scale
            // actually take): world = parentWorld * local, so
            // local = inverse(parentWorld) * world. Root-level nodes (no
            // parent, or a parent with no Node3D transform) get an
            // identity parentWorld, so this still degrades to the trivial
            // case correctly — not a separate code path.
            Mat4 world = sel->get_world_matrix();
            float snapValues[3] = {m_snapTranslate, m_snapTranslate, m_snapTranslate};
            if (m_gizmoOperation == ImGuizmo::ROTATE) snapValues[0] = snapValues[1] = snapValues[2] = m_snapRotateDeg;
            else if (m_gizmoOperation == ImGuizmo::SCALE)
                snapValues[0] = snapValues[1] = snapValues[2] = m_snapScale;
            bool changed = ImGuizmo::Manipulate(view.x, proj.x, (ImGuizmo::OPERATION)m_gizmoOperation,
                                                ImGuizmo::LOCAL, world.x, nullptr,
                                                m_snapEnabled ? snapValues : nullptr);
            bool using_now = ImGuizmo::IsUsing();
            if (using_now && !m_gizmoWasUsing)
            {
                // drag just started — capture the "before" state for undo
                m_gizmoDragStartPos = sel->get_position();
                m_gizmoDragStartEuler = sel->get_euler();
                m_gizmoDragStartScale = sel->get_scale();
            }
            if (changed)
            {
                Node3D* parent = sel->get_parent() ? sel->get_parent()->as<Node3D>() : nullptr;
                Mat4 parentWorld = parent ? parent->get_world_matrix() : Mat4::Identity();
                Mat4 local = Mat4::Inverse(parentWorld) * world;

                float t[3], r[3], s[3];
                ImGuizmo::DecomposeMatrixToComponents(local.x, t, r, s);
                sel->set_position(Vec3(t[0], t[1], t[2]));
                sel->set_euler(Vec3(r[0], r[1], r[2]) * (3.14159265f / 180.f));
                sel->set_scale(Vec3(s[0], s[1], s[2]));
            }
            if (!using_now && m_gizmoWasUsing)
            {
                // drag just ended — push one undo step for the whole drag
                TransformCommand* cmd = new TransformCommand();
                cmd->node = sel;
                cmd->beforePos = m_gizmoDragStartPos;
                cmd->beforeEuler = m_gizmoDragStartEuler;
                cmd->beforeScale = m_gizmoDragStartScale;
                cmd->afterPos = sel->get_position();
                cmd->afterEuler = sel->get_euler();
                cmd->afterScale = sel->get_scale();
                // already applied live during the drag — record without re-applying
                m_editor->commands().Execute(cmd);
            }
            m_gizmoWasUsing = using_now;
        }

        // Grass paint tool: LMB is repurposed to scatter clumps under the
        // brush instead of selecting/moving the cursor, while Paint Mode
        // is on and the current selection is a GrassSystemNode.
        GrassSystemNode* grassPaintTarget = nullptr;
        if (m_editor->grass_paint_active())
            if (Node* sel = m_editor->selected())
                grassPaintTarget = sel->as<GrassSystemNode>();

        if (grassPaintTarget && imageHovered && !overNavCube && !ImGui::GetIO().KeyAlt && !ImGuizmo::IsOver() &&
            !ImGuizmo::IsUsing() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            ImVec2 mouse = ImGui::GetMousePos();
            Vec3 rayOrigin, rayDir;
            ScreenToRay(view, proj, mouse.x - imgPos.x, mouse.y - imgPos.y, w, h, rayOrigin, rayDir);
            Vec3 hitPoint = RaycastWorldHit(m_editor->scene(), rayOrigin, rayDir);

            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                m_grassStrokeActive = true;
                m_grassStrokeBeforeClumps = grassPaintTarget->clumps();
                m_grassStrokeLastPos = hitPoint + Vec3(1.e6f, 0.f, 0.f); // force the first tick below
            }

            float radius = m_editor->grass_brush_radius();
            if ((hitPoint - m_grassStrokeLastPos).length() > radius * 0.25f)
            {
                unsigned seed = (unsigned)(ImGui::GetTime() * 1000.0) ^ (unsigned)(hitPoint.x * 97.f) ^
                                (unsigned)(hitPoint.z * 131.f);
                grassPaintTarget->fillArea(hitPoint, radius * 2.f, radius * 2.f,
                                           (int)m_editor->grass_brush_density(), m_editor->grass_brush_min_size(),
                                           m_editor->grass_brush_max_size(), seed);
                grassPaintTarget->build();
                m_grassStrokeLastPos = hitPoint;
            }
        }

        if (m_grassStrokeActive && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
        {
            m_grassStrokeActive = false;
            if (grassPaintTarget && grassPaintTarget->clumps().size() != m_grassStrokeBeforeClumps.size())
            {
                PaintGrassCommand* cmd = new PaintGrassCommand();
                cmd->node = grassPaintTarget;
                cmd->before = m_grassStrokeBeforeClumps;
                cmd->after = grassPaintTarget->clumps();
                // already applied live during the stroke — record without re-applying (see TransformCommand)
                m_editor->commands().Execute(cmd);
            }
        }

        // Tree paint tool: same shape as the Grass paint tool above, for a
        // selected TreeSystemNode while its own Paint Mode is on.
        TreeSystemNode* treePaintTarget = nullptr;
        if (m_editor->tree_paint_active())
            if (Node* sel = m_editor->selected())
                treePaintTarget = sel->as<TreeSystemNode>();

        if (treePaintTarget && imageHovered && !overNavCube && !ImGui::GetIO().KeyAlt && !ImGuizmo::IsOver() &&
            !ImGuizmo::IsUsing() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            ImVec2 mouse = ImGui::GetMousePos();
            Vec3 rayOrigin, rayDir;
            ScreenToRay(view, proj, mouse.x - imgPos.x, mouse.y - imgPos.y, w, h, rayOrigin, rayDir);
            Vec3 hitPoint = RaycastWorldHit(m_editor->scene(), rayOrigin, rayDir);

            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                m_treeStrokeActive = true;
                m_treeStrokeBeforeTrees = treePaintTarget->trees();
                m_treeStrokeLastPos = hitPoint + Vec3(1.e6f, 0.f, 0.f); // force the first tick below
            }

            float radius = m_editor->tree_brush_radius();
            if ((hitPoint - m_treeStrokeLastPos).length() > radius * 0.5f)
            {
                unsigned seed = (unsigned)(ImGui::GetTime() * 1000.0) ^ (unsigned)(hitPoint.x * 97.f) ^
                                (unsigned)(hitPoint.z * 131.f);
                bool randomAtlas = m_editor->tree_paint_random_atlas();
                treePaintTarget->fillArea(hitPoint, radius * 2.f, radius * 2.f,
                                          (int)m_editor->tree_brush_density(), m_editor->tree_brush_min_size(),
                                          m_editor->tree_brush_max_size(), seed,
                                          randomAtlas ? -1 : m_editor->tree_paint_atlas_col(),
                                          randomAtlas ? -1 : m_editor->tree_paint_atlas_row());
                treePaintTarget->build();
                m_treeStrokeLastPos = hitPoint;
            }
        }

        if (m_treeStrokeActive && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
        {
            m_treeStrokeActive = false;
            if (treePaintTarget && treePaintTarget->trees().size() != m_treeStrokeBeforeTrees.size())
            {
                PaintTreeCommand* cmd = new PaintTreeCommand();
                cmd->node = treePaintTarget;
                cmd->before = m_treeStrokeBeforeTrees;
                cmd->after = treePaintTarget->trees();
                // already applied live during the stroke — record without re-applying (see TransformCommand)
                m_editor->commands().Execute(cmd);
            }
        }

        // TerrainLod height-paint tool: LMB raises, Shift+LMB lowers,
        // Ctrl+LMB smooths — applied every frame while held (not throttled
        // like the scatter brushes above; a sculpt brush needs continuous
        // feedback), strength scaled by dt so it's rate-independent.
        TerrainLodNode* terrainLodPaintTarget = nullptr;
        if (m_editor->terrainlod_paint_active())
            if (Node* sel = m_editor->selected())
                terrainLodPaintTarget = sel->as<TerrainLodNode>();

        if (terrainLodPaintTarget && imageHovered && !overNavCube && !ImGuizmo::IsOver() &&
            !ImGuizmo::IsUsing() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            ImVec2 mouse = ImGui::GetMousePos();
            Vec3 rayOrigin, rayDir;
            ScreenToRay(view, proj, mouse.x - imgPos.x, mouse.y - imgPos.y, w, h, rayOrigin, rayDir);
            Vec3 hitPoint = RaycastWorldHit(m_editor->scene(), rayOrigin, rayDir);

            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                m_terrainLodStrokeActive = true;
                int n = terrainLodPaintTarget->height_map_size();
                const float* hd = terrainLodPaintTarget->height_data();
                m_terrainLodStrokeBeforeHeights.assign(hd, hd + (size_t)n * n);
            }

            float radius = m_editor->terrainlod_brush_radius();
            float dt = ImGui::GetIO().DeltaTime;
            if (ImGui::GetIO().KeyCtrl)
                terrainLodPaintTarget->smooth_area(hitPoint.x, hitPoint.z, radius,
                                                   m_editor->terrainlod_smooth_iterations());
            else
            {
                float delta = m_editor->terrainlod_brush_strength() * dt;
                if (ImGui::GetIO().KeyShift) delta = -delta;
                terrainLodPaintTarget->modify_height(hitPoint.x, hitPoint.z, delta, radius);
            }
        }

        if (m_terrainLodStrokeActive && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
        {
            m_terrainLodStrokeActive = false;
            if (terrainLodPaintTarget)
            {
                int n = terrainLodPaintTarget->height_map_size();
                const float* hd = terrainLodPaintTarget->height_data();
                std::vector<float> after(hd, hd + (size_t)n * n);
                if (after != m_terrainLodStrokeBeforeHeights)
                {
                    PaintTerrainLodCommand* cmd = new PaintTerrainLodCommand();
                    cmd->node = terrainLodPaintTarget;
                    cmd->before = m_terrainLodStrokeBeforeHeights;
                    cmd->after = after;
                    // already applied live during the stroke — record without re-applying (see TransformCommand)
                    m_editor->commands().Execute(cmd);
                }
            }
        }

        if (!grassPaintTarget && !treePaintTarget && !terrainLodPaintTarget && imageHovered && !overNavCube &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
            ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyAlt && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing())
        {
            // Shift+Click moves the 3D cursor (Blender-style) instead of
            // selecting — lands on whatever mesh is under the cursor, or on
            // the y=0 ground plane if nothing's there
            ImVec2 mouse = ImGui::GetMousePos();
            Vec3 rayOrigin, rayDir;
            ScreenToRay(view, proj, mouse.x - imgPos.x, mouse.y - imgPos.y, w, h, rayOrigin, rayDir);
            m_editor->set_cursor_pos(RaycastWorldHit(m_editor->scene(), rayOrigin, rayDir));
        }
        else if (!grassPaintTarget && !treePaintTarget && !terrainLodPaintTarget && imageHovered &&
                 !overNavCube && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                 !ImGui::GetIO().KeyAlt && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing())
        {
            ImVec2 mouse = ImGui::GetMousePos();
            Vec3 rayOrigin, rayDir;
            ScreenToRay(view, proj, mouse.x - imgPos.x, mouse.y - imgPos.y, w, h, rayOrigin, rayDir);

            float bestT = FLT_MAX;
            Node* bestNode = nullptr;
            int bestWaypointIdx = -1;
            PickNodeRec(&m_editor->scene().root(), rayOrigin, rayDir, bestT, bestNode, &bestWaypointIdx);
            m_editor->set_selected(bestNode); // resets selected_waypoint() to -1 first
            if (bestNode && bestNode->as<WayPointNode>()) m_editor->set_selected_waypoint(bestWaypointIdx);
        }
    }

    ImGui::End();
}
