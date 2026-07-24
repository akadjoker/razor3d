#include "Editor.hpp"
#include "EditorPanel.hpp"
#include "panels/ViewportPanel.hpp"
#include "panels/HierarchyPanel.hpp"
#include "panels/InspectorPanel.hpp"
#include "panels/ConsolePanel.hpp"
#include "panels/SettingsPanel.hpp"

#include <imgui.h>
#include <imgui_internal.h> // DockBuilder* — building the default layout once, see DrawDockspace()
#include <backends/imgui_impl_sdl2.h>
#include <backends/imgui_impl_opengl3.h>
#include <coregl/gl_renderer.hpp>

#include <scene/MeshInstance.hpp>
#include <scene/AssetManager.hpp>
#include <scene/Material.hpp>
#include <vector>
#include <cstdio>
#include <GL/gl.h> // TEMP debug screenshot only, see COREGL_SHOT below

Editor::Editor(SDL_Window* window, void* glContext) : m_window(window), m_glContext(glContext)
{
    m_renderer.init();
    m_renderer.enable_shadows(); // SettingsPanel's "Shadows Active" toggle needs a shadow map to toggle
    BuildTestScene();
    m_renderer.build_spatial_index(m_scene);
    BuildPanels();
}

Editor::~Editor()
{
    for (EditorPanel* p : m_panels)
        delete p;
}

void Editor::BuildPanels()
{
    // order here is only the initial dock/tab order — docking layout is
    // otherwise entirely user-driven once the window opens
    m_panels.push_back(new ViewportPanel(this));
    m_panels.push_back(new HierarchyPanel(this));
    m_panels.push_back(new InspectorPanel(this));
    m_panels.push_back(new ConsolePanel(this));
    m_panels.push_back(new SettingsPanel(this));
}

void Editor::BuildTestScene()
{
    // No scene load/save exists yet (see the plan) — Editor always opens
    // onto the same hand-built scene for now, same convention every demo/
    // game in this repo uses for its own startup content.
    assets::AssetManager& assets = assets::AssetManager::instance();

    Mesh* cube = assets.createCube("editor_cube", 1.f, 1.f, 1.f);
    cube->upload();
    Material* cubeMat = m_scene.create_material(0.7f, 0.4f, 0.3f);
    MeshInstance* cubeInst = m_scene.root().create_child<MeshInstance>("Cube");
    cubeInst->set_mesh(cube);
    cubeInst->set_material(cubeMat);

    Mesh* sphere = assets.createSphere("editor_sphere", 0.75f);
    sphere->upload();
    Material* sphereMat = m_scene.create_material(0.3f, 0.5f, 0.8f);
    MeshInstance* sphereInst = m_scene.root().create_child<MeshInstance>("Sphere");
    sphereInst->set_mesh(sphere);
    sphereInst->set_material(sphereMat);
    sphereInst->set_position(2.5f, 0.f, 0.f);

    Mesh* ground = assets.createCube("editor_ground", 10.f, 0.1f, 10.f);
    ground->upload();
    Material* groundMat = m_scene.create_material(0.5f, 0.5f, 0.5f);
    MeshInstance* groundInst = m_scene.root().create_child<MeshInstance>("Ground");
    groundInst->set_mesh(ground);
    groundInst->set_material(groundMat);
    groundInst->set_position(0.f, -1.f, 0.f);

    // light_dir/sky/ambient/shadows-active are SettingsPanel's own state
    // (see ProjectSettings) — it applies its defaults right after
    // construction (BuildPanels(), called after this), not set here to
    // avoid two places owning the same renderer knobs
    m_scene.ready();
}

void Editor::DrawDockspace()
{
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);

    ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar |
                                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                 ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_MenuBar;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::Begin("EditorDockspaceHost", nullptr, hostFlags);
    ImGui::PopStyleVar(3);

    DrawMainMenuBar();

    ImGuiID dockspaceId = ImGui::GetID("EditorDockspace");

    // Default layout, built ONCE — same DockBuilder pattern and ORDER as
    // tmp/Editor/Source's Editor.cpp (BeginDockSpace): the builder block
    // runs BEFORE the ImGui::DockSpace() call below, not after (DockSpace()
    // is what makes an already-built node structure live/interactive each
    // frame — building it afterward was this editor's actual "lost
    // windows" bug, every panel opened as a separate floating window
    // because DockSpace() ran against a not-yet-built node). Only runs the
    // first time this dockspace node exists, so it never fights the user's
    // own rearranging on later frames.
    if (!ImGui::DockBuilderGetNode(dockspaceId))
    {
        ImGui::DockBuilderRemoveNode(dockspaceId);
        ImGui::DockBuilderAddNode(dockspaceId);
        ImGui::DockBuilderSetNodeSize(dockspaceId, viewport->WorkSize);

        ImGuiID dockMain = dockspaceId;
        ImGuiID dockRight = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Right, 0.25f, nullptr, &dockMain);
        ImGuiID dockLeft = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Left, 0.2f, nullptr, &dockMain);
        ImGuiID dockBottom = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Down, 0.25f, nullptr, &dockMain);

        ImGui::DockBuilderDockWindow("Viewport", dockMain);
        ImGui::DockBuilderDockWindow("Hierarchy", dockLeft);
        ImGui::DockBuilderDockWindow("Inspector", dockRight);
        ImGui::DockBuilderDockWindow("Console", dockBottom);
        ImGui::DockBuilderDockWindow("Settings", dockBottom); // tabs with Console — occasional-use, see SettingsPanel.hpp

        ImGui::DockBuilderFinish(dockspaceId);
    }

    ImGui::DockSpace(dockspaceId, ImVec2(0.f, 0.f), ImGuiDockNodeFlags_None);

    ImGui::End();
}

void Editor::DrawMainMenuBar()
{
    if (!ImGui::BeginMenuBar()) return;

    if (ImGui::BeginMenu("File"))
    {
        // no scene load/save yet — see the plan's "What NOT to do"
        ImGui::MenuItem("New Scene (not implemented yet)", nullptr, false, false);
        ImGui::Separator();
        if (ImGui::MenuItem("Quit")) m_running = false;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit"))
    {
        if (ImGui::MenuItem("Undo", "Ctrl+Z", false, m_commands.can_undo())) m_commands.Undo();
        if (ImGui::MenuItem("Redo", "Ctrl+Y", false, m_commands.can_redo())) m_commands.Redo();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Windows"))
    {
        for (EditorPanel* p : m_panels)
        {
            bool active = p->active();
            if (ImGui::MenuItem(p->name(), nullptr, active)) p->set_active(!active);
        }
        ImGui::EndMenu();
    }

    ImGui::EndMenuBar();
}

void Editor::RunFrame(float dt)
{
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    // Ctrl+Z / Ctrl+Y checked here, before any panel gets a chance to eat
    // the keypress as text input — matches the plan's "checked before
    // forwarding input to panels" note in Command.hpp's own doc comment.
    ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput && io.KeyCtrl)
    {
        if (ImGui::IsKeyPressed(ImGuiKey_Z)) m_commands.Undo();
        if (ImGui::IsKeyPressed(ImGuiKey_Y)) m_commands.Redo();
    }

    DrawDockspace();

    for (EditorPanel* p : m_panels)
        if (p->active()) p->OnImGui();

    m_scene.update(dt);

    // Guaranteed-correct screen bind for the final composite, independent
    // of what any panel did: ViewportPanel's own BindScreen() call (after
    // its draw_view()) only runs when its content region is non-empty —
    // skipped on frames where the dock layout hasn't given it a size yet
    // (e.g. frame 1, before docking settles). Without this, the FBO left
    // bound by ViewportPanel's CONSTRUCTOR (AttachTexture binds the FBO to
    // attach to it, and nothing ever unbound it before the first panel
    // ever ran) stays bound for the WHOLE frame — Clear() and ImGui's own
    // draw both silently land in that throwaway 1x1 offscreen texture
    // instead of the real screen, which reads as "window opens but shows
    // pure black" (not even the clear color) since the actual backbuffer
    // is never touched at all.
    gl::Renderer::BindScreen();

    ImGui::Render();
    int dw, dh;
    SDL_GL_GetDrawableSize(m_window, &dw, &dh);
    gl::Renderer::Viewport(0, 0, dw, dh);
    gl::Renderer::ClearColor(0.1f, 0.1f, 0.1f, 1.f);
    gl::Renderer::Clear(true, true);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    // COREGL_SHOT=1 dumps one ground-truth PPM of the back buffer via
    // glReadPixels right before swap — for headless verification. Raw
    // X11 window capture (xwd/import) can't reliably read GL-rendered
    // (DRI-presented) window content on this setup; this bypasses that.
    // Waits 30 frames first so docking has settled (frame 1's layout is
    // not representative — panels haven't been placed into the dockspace
    // yet).
    static int frameCounter = 0;
    static bool shotWritten = false;
    ++frameCounter;
    if (!shotWritten && frameCounter >= 30 && getenv("COREGL_SHOT"))
    {
        shotWritten = true;
        std::vector<unsigned char> pixels((size_t)dw * dh * 3);
        glReadPixels(0, 0, dw, dh, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
        FILE* f = fopen("/tmp/editor_shot.ppm", "wb");
        if (f)
        {
            fprintf(f, "P6\n%d %d\n255\n", dw, dh);
            for (int y = dh - 1; y >= 0; --y)
                fwrite(pixels.data() + (size_t)y * dw * 3, 1, (size_t)dw * 3, f);
            fclose(f);
            printf("COREGL_SHOT: wrote /tmp/editor_shot.ppm\n");
        }
    }

    SDL_GL_SwapWindow(m_window);
}

void Editor::Run()
{
    Uint64 lastTicks = SDL_GetPerformanceCounter();
    const Uint64 freq = SDL_GetPerformanceFrequency();

    while (m_running)
    {
        SDL_Event ev;
        while (SDL_PollEvent(&ev))
        {
            ImGui_ImplSDL2_ProcessEvent(&ev);
            if (ev.type == SDL_QUIT) m_running = false;
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_ESCAPE &&
                !ImGui::GetIO().WantTextInput)
                m_running = false;
        }
        if (!m_running) break;

        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)((double)(now - lastTicks) / (double)freq);
        lastTicks = now;
        if (dt > 0.1f) dt = 0.1f;

        RunFrame(dt);
    }
}
