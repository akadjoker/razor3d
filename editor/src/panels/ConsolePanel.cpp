#include "ConsolePanel.hpp"
#include "../Editor.hpp"
#include <coregl/gl_log.hpp>
#include <imgui.h>

// gl::Log::Callback is a plain C function pointer (no user-data slot), so
// the bridge to a ConsolePanel instance has to go through a static — there
// is only ever one ConsolePanel per Editor process, so this is safe.
static ConsolePanel* g_activeConsole = nullptr;

static void LogCallback(gl::LogLevel level, const char* message)
{
    if (!g_activeConsole) return;
    const char* prefix = level == gl::LogLevel::ERROR ? "[error] " : level == gl::LogLevel::WARN ? "[warn] " : "[info] ";
    std::string line = std::string(prefix) + message;
    g_activeConsole->AppendLine(line.c_str());
}

ConsolePanel::ConsolePanel(Editor* editor) : EditorPanel("Console", editor)
{
    g_activeConsole = this;
    gl::Log::SetCallback(LogCallback);
}

ConsolePanel::~ConsolePanel()
{
    if (g_activeConsole == this)
    {
        gl::Log::SetCallback(nullptr); // restore the platform default backend
        g_activeConsole = nullptr;
    }
}

void ConsolePanel::AppendLine(const char* line)
{
    if (!m_buffer.empty()) m_buffer += '\n';
    m_buffer += line;
    m_console.SetText(m_buffer);
}

void ConsolePanel::OnImGui()
{
    if (!ImGui::Begin(m_name.c_str(), &m_active))
    {
        ImGui::End();
        return;
    }

    m_console.Render("Console", "engine log", true, ImGui::GetContentRegionAvail().y);

    ImGui::End();
}
