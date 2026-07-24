// razor3d editor — entry point. Setup/teardown ONLY (SDL window + GL
// context + ImGui context/backends, construct Editor, run, shutdown) — no
// frame-loop logic here at all, that all lives in Editor::Run()/RunFrame().
// See the plan's code-organization rule.

#include <scene/Filesystem.hpp>
#include <imgui.h>
#include <backends/imgui_impl_sdl2.h>
#include <backends/imgui_impl_opengl3.h>
#include <cstdio>
#include "Device.hpp"
#include "Editor.hpp"
#include "EditorTheme.hpp"
#include "AppSettings.hpp"

int main(int, char**)
{
    // reopen at the same size/position/monitor (and maximized state) as
    // last session — AppSettings' window_w/h are -1 until the first save,
    // which is when these fall back to the original fixed defaults
    AppSettings& appSettings = AppSettings::instance();
    int startW = appSettings.window_w() > 0 ? appSettings.window_w() : 1600;
    int startH = appSettings.window_h() > 0 ? appSettings.window_h() : 900;
    int startX = appSettings.window_x() >= 0 ? appSettings.window_x() : SDL_WINDOWPOS_CENTERED;
    int startY = appSettings.window_y() >= 0 ? appSettings.window_y() : SDL_WINDOWPOS_CENTERED;

    Device device;
    if (!device.Create("razor3d editor", startX, startY, startW, startH, appSettings.window_maximized()))
        return 1;
    SDL_Window* window = device.window();
    SDL_GLContext glContext = device.gl_context();

    // asset lookup from the repo root, the build dir, or one/two levels
    // deeper — same multi-root search every demo/game already relies on
    fs::getFilesystem().addFolder(".");
    fs::getFilesystem().addFolder("..");
    fs::getFilesystem().addFolder("../..");
    fs::getFilesystem().addFolder("../../..");

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    ApplyEditorTheme();

    // Default font must be added before the icon font merge below (merge
    // mode layers glyphs onto whatever was added last).
    io.Fonts->AddFontDefault();
    if (!LoadEditorIconFont(io))
        fprintf(stderr, "LoadEditorIconFont: failed to load Material Design Icons\n");

    bool sdl2BackendOk = ImGui_ImplSDL2_InitForOpenGL(window, glContext);
    bool gl3BackendOk = ImGui_ImplOpenGL3_Init("#version 430 core");
    printf("ImGui_ImplSDL2_InitForOpenGL: %s | ImGui_ImplOpenGL3_Init: %s\n", sdl2BackendOk ? "ok" : "FAILED",
          gl3BackendOk ? "ok" : "FAILED");

    {
        Editor editor(window, glContext);
        editor.Run();
    } // Editor destructor runs (frees panels/GPU-adjacent state, saves the scene) before the GL context goes away below

    // capture geometry while the window still exists — SDL_GetWindowPosition/
    // Size read garbage once maximized (report the pre-maximize size), so
    // save the maximized flag separately and restore via SDL_MaximizeWindow
    // instead of trying to persist the maximized pixel geometry itself
    bool maximized = (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) != 0;
    int winX, winY, winW, winH;
    SDL_GetWindowPosition(window, &winX, &winY);
    SDL_GetWindowSize(window, &winW, &winH);
    appSettings.set_window_geometry(winX, winY, winW, winH, maximized);

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();

    device.Destroy();
    return 0;
}
