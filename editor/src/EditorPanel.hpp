#pragma once

#include <string>

class Editor;

// Base class every dockable panel inherits — mirrors tmp/Editor/Source's
// own EditorPanel.h (the Lumos editor reference), trimmed to what this
// editor actually needs. A panel owns ALL of its own immediate-mode state
// (member variables, each with a one-line comment) and ALL of its own
// ImGui calls — Editor.cpp never draws panel-specific widgets itself, it
// only loops over panels calling OnImGui(). See the plan's "code
// organization rule": no ImGui state as locals/statics inside a draw
// function, no panel logic inlined into Editor's frame loop.
class EditorPanel
{
public:
    explicit EditorPanel(const char* name, Editor* editor) : m_name(name), m_editor(editor) {}
    virtual ~EditorPanel() = default;

    // Draws this panel's ImGui::Begin/.../End window. Called once per
    // frame by Editor::run(), only while m_active.
    virtual void OnImGui() = 0;

    const char* name() const { return m_name.c_str(); }
    bool active() const { return m_active; }
    void set_active(bool active) { m_active = active; }

protected:
    Editor* m_editor; // owning Editor — panels reach the Scene/selection/CommandStack through this
    std::string m_name;
    bool m_active = true; // whether this panel's window is currently shown
};
