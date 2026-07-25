#include "GamePanel.hpp"
#include "../Editor.hpp"
#include <coregl/gl_renderer.hpp>
#include <imgui.h>
#include <imgui_internal.h> // window->Hidden — skip the render when this panel is a docked-but-inactive tab
#include <scene/Camera3D.hpp>

namespace
{
struct AspectPreset
{
    const char* label;
    int w, h; // ignored for the "Free" entry (index 0)
};
const AspectPreset kPresets[] = {
    {"Free", 0, 0}, {"16:9  1920x1080", 1920, 1080}, {"4:3  1024x768", 1024, 768}, {"1:1  1024x1024", 1024, 1024},
};
} // namespace

GamePanel::GamePanel(Editor* editor) : EditorPanel("Game", editor)
{
    // DEPTH24 to match SceneRenderer's m_hdrDepth format — the post-process
    // path blits depth from there into this target, and glBlitFramebuffer
    // requires matching depth formats or it silently no-ops
    m_depthTex.LoadDepth(1, 1, gl::TextureFormat::DEPTH24);
    m_colorTex.Load2D(nullptr, 1, 1, gl::TextureFormat::RGBA8);
    m_fbo.AttachTexture(m_colorTex, gl::Attachment::COLOR0);
    m_fbo.AttachTexture(m_depthTex, gl::Attachment::DEPTH);
    gl::Renderer::BindScreen();
}

GamePanel::~GamePanel() = default;

void GamePanel::EnsureTarget(int w, int h)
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

void GamePanel::DrawToolbar()
{
    ImGui::SetNextItemWidth(160.f);
    if (ImGui::BeginCombo("##aspect", kPresets[m_aspectPreset].label))
    {
        for (int i = 0; i < (int)(sizeof(kPresets) / sizeof(kPresets[0])); ++i)
            if (ImGui::Selectable(kPresets[i].label, i == m_aspectPreset)) m_aspectPreset = i;
        ImGui::EndCombo();
    }

    if (m_aspectPreset != 0)
    {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110.f);
        const char* fitLabels[] = {"Stretch", "Letterbox", "Crop"};
        int fitIndex = (int)m_fitMode;
        if (ImGui::BeginCombo("##fit", fitLabels[fitIndex]))
        {
            for (int i = 0; i < 3; ++i)
                if (ImGui::Selectable(fitLabels[i], i == fitIndex)) m_fitMode = (ViewportFitMode)i;
            ImGui::EndCombo();
        }
    }
    ImGui::Separator();
}

void GamePanel::OnImGui()
{
    if (!ImGui::Begin(m_name.c_str(), &m_active))
    {
        ImGui::End();
        return;
    }

    // Begin() still returns true for a docked tab that isn't the one on top
    // (only its title bar exists) — without this check this panel's full
    // scene + shadow + post-process render ran every frame even while the
    // Viewport tab was the one actually showing, silently doubling GPU cost
    if (ImGui::GetCurrentWindow()->Hidden)
    {
        ImGui::End();
        return;
    }

    DrawToolbar();

    Camera3D* cam = m_editor->scene().get_active_camera();
    if (!cam)
    {
        ImGui::TextDisabled("No active camera in this scene");
        ImGui::End();
        return;
    }

    // own child region below the toolbar, scrolling disabled — Crop mode
    // deliberately draws the image larger than the available area (the
    // overflow is meant to be clipped, not to push the toolbar out of view
    // via the window's own scroll)
    ImGui::BeginChild("##game_image_region", ImVec2(0, 0), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImVec2 avail = ImGui::GetContentRegionAvail();
    int panelW = (int)avail.x, panelH = (int)avail.y;
    if (panelW > 0 && panelH > 0)
    {
        bool free = m_aspectPreset == 0;
        int renderW = free ? panelW : kPresets[m_aspectPreset].w;
        int renderH = free ? panelH : kPresets[m_aspectPreset].h;
        EnsureTarget(renderW, renderH);

        cam->set_viewport_size(renderW, renderH);
        Vec3 camFwd = Mat4(cam->get_global_rotation()) * Vec3(0.f, 0.f, -1.f);
        m_editor->renderer().update_terrain_cameras(m_editor->scene(), cam->get_global_position(), camFwd,
                                                     cam->get_fov(), renderH);
        m_editor->renderer().update_skinned_meshes(m_editor->scene());
        m_editor->renderer().draw_shadow_views(m_editor->scene(), cam);
        m_editor->renderer().update_lights(m_editor->scene());
        m_editor->renderer().capture_water_and_mirrors(m_editor->scene(), cam->get_view_matrix(),
                                                        cam->get_projection_matrix(), cam->get_global_position(),
                                                        *cam, renderW, renderH);

        SceneRenderer::RenderView rv;
        rv.view = cam->get_view_matrix();
        rv.proj = cam->get_projection_matrix();
        rv.target = &m_fbo;
        rv.w = renderW;
        rv.h = renderH;
        rv.cam_pos = cam->get_global_position();
        m_editor->renderer().draw_view_post(m_editor->scene(), rv);
        m_editor->renderer().draw_scene_effects(m_editor->scene(), rv.view, rv.proj, rv.cam_pos, *cam);
        m_editor->renderer().update_lensflares(m_editor->scene(), *cam);

        gl::Renderer::BindScreen();
        int windowW, windowH;
        SDL_GL_GetDrawableSize(SDL_GL_GetCurrentWindow(), &windowW, &windowH);
        gl::Renderer::Viewport(0, 0, windowW, windowH);

        if (free)
        {
            ImGui::Image((ImTextureID)(intptr_t)m_colorTex.GetHandle(), avail, ImVec2(0, 1), ImVec2(1, 0));
        }
        else
        {
            ViewportRect fit = compute_viewport_fit(panelW, panelH, renderW, renderH, m_fitMode);
            ImVec2 cursor = ImGui::GetCursorPos();
            ImGui::SetCursorPos(ImVec2(cursor.x + (float)fit.x, cursor.y + (float)fit.y));
            ImGui::Image((ImTextureID)(intptr_t)m_colorTex.GetHandle(), ImVec2((float)fit.w, (float)fit.h),
                        ImVec2(0, 1), ImVec2(1, 0));
        }
    }

    ImGui::EndChild();

    ImGui::End();
}
