#pragma once

#include <coregl/gl_framebuffer.hpp>
#include <coregl/gl_texture.hpp>
#include <scene/ViewportFit.hpp>
#include "../EditorPanel.hpp"

// Read-only preview through Scene::get_active_camera() — own offscreen
// target, same draw_view() approach as ViewportPanel, but no fly camera, no
// gizmo, no picking: this is "what the game's own camera sees", not an
// editing view. No Play/Pause/scene-logic execution yet (see CLAUDE.md's
// "what's next" — that's what would turn this into an actual Game view;
// until then it's a live preview panel, nothing runs that wouldn't already
// run with the Viewport open).
class GamePanel : public EditorPanel
{
public:
    explicit GamePanel(Editor* editor);
    ~GamePanel() override;

    void OnImGui() override;

private:
    void EnsureTarget(int w, int h);
    void DrawToolbar(); // aspect preset + fit mode

    gl::FrameBuffer m_fbo;
    gl::Texture m_colorTex;
    gl::Texture m_depthTex;
    int m_targetW = 0, m_targetH = 0;

    // index 0 = "Free" (match the panel exactly, no bars, aspect follows
    // whatever the panel is resized to); any other = a fixed virtual
    // resolution rendered then fit into the panel via compute_viewport_fit
    int m_aspectPreset = 0;
    ViewportFitMode m_fitMode = ViewportFitMode::Letterbox;
};
