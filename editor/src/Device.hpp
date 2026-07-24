#pragma once

#include <SDL2/SDL.h>

// SDL2 window + GL 4.3 core context + coregl init/shutdown — the same
// boilerplate every demo already has via demos/demo_app.hpp's DemoApp, but
// that header lives under demos/ and pulls in gif recording + the Input::
// static system, both demo-specific. This is the editor's own equivalent:
// same SDL/GL setup shape, none of that. Not shared with demos/games on
// purpose — nothing under demos/ or games/ includes this, so nothing there
// has to change if this evolves.
class Device
{
public:
    bool Create(const char* title, int x, int y, int w, int h, bool maximized);
    void Destroy();

    SDL_Window* window() const { return m_window; }
    void* gl_context() const { return m_glContext; }

    void DrawableSize(int* w, int* h) const;
    void SwapWindow() const;

private:
    SDL_Window* m_window = nullptr;
    SDL_GLContext m_glContext = nullptr;
};
