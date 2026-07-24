#include "ViewportPanel.hpp"
#include "../Editor.hpp"
#include "../Command.hpp"
#include <coregl/gl_renderer.hpp>
#include <imgui.h>
#include <ImGuizmo.h>
#include <IconsMaterialDesignIcons.h>
#include <scene/Node3D.hpp>
#include <cmath>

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

ViewportPanel::ViewportPanel(Editor* editor) : EditorPanel("Viewport", editor)
{
    m_depthTex.LoadDepth(1, 1);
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
    m_depthTex.LoadDepth(w, h);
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

    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) m_looking = true;
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Right)) m_looking = false;

    if (hovered && io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_orbiting = true;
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

void ViewportPanel::OnImGui()
{
    if (!ImGui::Begin(m_name.c_str(), &m_active))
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

        Vec3 fwd(sinf(m_camYaw) * cosf(m_camPitch), sinf(m_camPitch), -cosf(m_camYaw) * cosf(m_camPitch));
        Mat4 view = Mat4::LookAt(m_camPos, m_camPos + fwd, Vec3(0.f, 1.f, 0.f));
        // Mat4::Perspective takes fovY in DEGREES (does its own Pi/360
        // conversion internally, see Math.hpp) — m_camFov already is one.
        Mat4 proj = Mat4::Perspective((double)m_camFov, (double)w / (double)h, 0.05, 1000.0);

        SceneRenderer::RenderView rv;
        rv.view = view;
        rv.proj = proj;
        rv.target = &m_fbo;
        rv.w = w;
        rv.h = h;
        rv.cam_pos = m_camPos;
        m_editor->renderer().draw_view(m_editor->scene(), rv);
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

        // gizmo overlay, drawn over the image we just placed
        ImGuizmo::SetDrawlist();
        ImVec2 imgPos = ImGui::GetItemRectMin();
        ImGuizmo::SetRect(imgPos.x, imgPos.y, avail.x, avail.y);

        Node* selNode = m_editor->selected();
        Node3D* sel = (m_gizmoOperation >= 0 && selNode) ? selNode->as<Node3D>() : nullptr;
        if (sel)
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
            bool changed = ImGuizmo::Manipulate(view.x, proj.x, (ImGuizmo::OPERATION)m_gizmoOperation,
                                                ImGuizmo::LOCAL, world.x);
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
    }

    ImGui::End();
}
