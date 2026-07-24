#include "Device.hpp"
#include <coregl/gl_core.hpp>
#include <cstdio>

bool Device::Create(const char* title, int x, int y, int w, int h, bool maximized)
{
    if (SDL_Init(SDL_INIT_VIDEO) != 0)
    {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return false;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    m_window = SDL_CreateWindow(title, x, y, w, h, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if (!m_window)
    {
        fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        SDL_Quit();
        return false;
    }
    if (maximized) SDL_MaximizeWindow(m_window);

    m_glContext = SDL_GL_CreateContext(m_window);
    if (!m_glContext)
    {
        fprintf(stderr, "SDL_GL_CreateContext: %s\n", SDL_GetError());
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
        SDL_Quit();
        return false;
    }
    SDL_GL_SetSwapInterval(1);

    if (!gl::Renderer::Init(SDL_GL_GetProcAddress))
    {
        fprintf(stderr, "gl::Renderer::Init failed\n");
        Destroy();
        return false;
    }

    printf("GL version : %s\n", gl::Renderer::GetVersionString());
    printf("GL renderer: %s\n", gl::Renderer::GetRendererString());
    return true;
}

void Device::DrawableSize(int* w, int* h) const
{
    SDL_GL_GetDrawableSize(m_window, w, h);
}

void Device::SwapWindow() const
{
    SDL_GL_SwapWindow(m_window);
}

void Device::Destroy()
{
    gl::Renderer::Shutdown();
    if (m_glContext) SDL_GL_DeleteContext(m_glContext);
    if (m_window) SDL_DestroyWindow(m_window);
    SDL_Quit();
    m_window = nullptr;
    m_glContext = nullptr;
}
