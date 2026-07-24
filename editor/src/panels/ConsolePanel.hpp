#pragma once

#include "../EditorPanel.hpp"
#include <ImGuiConsole.h>
#include <string>

// Wraps the user's own ImGuiConsole widget (vendor/widgets/), fed from
// gl::Log::SetCallback — every gl::Log::Info/Warn/Error call anywhere in
// the engine (shader compile errors, incomplete framebuffers, GL debug
// output, ...) shows up here live. ImGuiConsole itself only exposes
// SetText/GetText (whole-buffer replace), not an Append — so this panel
// keeps its own growing std::string and calls SetText() each time a new
// line arrives.
class ConsolePanel : public EditorPanel
{
public:
    explicit ConsolePanel(Editor* editor);
    ~ConsolePanel() override;

    void OnImGui() override;

    // Called from the static gl::Log bridge (LogCallback, in the .cpp) —
    // appends one formatted line and refreshes mConsole's text.
    void AppendLine(const char* line);

private:
    ImGuiConsole m_console;
    std::string m_buffer; // full accumulated log text handed to m_console.SetText()
};
