// razor3d editor — entry point. Setup/teardown ONLY (SDL window + GL
// context + ImGui context/backends, construct Editor, run, shutdown) — no
// frame-loop logic here at all, that all lives in Editor::Run()/RunFrame().
// See the plan's code-organization rule.

#include <coregl/gl_core.hpp>
#include <scene/Filesystem.hpp>
#include <SDL2/SDL.h>
#include <imgui.h>
#include <backends/imgui_impl_sdl2.h>
#include <backends/imgui_impl_opengl3.h>
#include <cstdio>
#include "Editor.hpp"
#include "EditorTheme.hpp"

int main(int, char**)
{
    if (SDL_Init(SDL_INIT_VIDEO) != 0)
    {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    SDL_Window* window = SDL_CreateWindow("razor3d editor", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                          1600, 900, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if (!window)
    {
        fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_GLContext glContext = SDL_GL_CreateContext(window);
    if (!glContext)
    {
        fprintf(stderr, "SDL_GL_CreateContext: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_GL_SetSwapInterval(1);

    if (!gl::Renderer::Init(SDL_GL_GetProcAddress))
    {
        fprintf(stderr, "gl::Renderer::Init failed\n");
        SDL_GL_DeleteContext(glContext);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    printf("GL version : %s\n", gl::Renderer::GetVersionString());
    printf("GL renderer: %s\n", gl::Renderer::GetRendererString());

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
    } // Editor destructor runs (frees panels/GPU-adjacent state) before the GL context goes away below

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();

    gl::Renderer::Shutdown();
    SDL_GL_DeleteContext(glContext);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
