#pragma once

#include <string>

class Editor;

// ImGui drag-drop payload type shared between AssetsPanel (source, any
// row/tile) and any drop target (e.g. InspectorPanel's texture pickers) —
// payload data is just the dragged AssetEntry::name, NUL-terminated; the
// drop side resolves it back through AssetManager rather than needing a
// separate payload type per asset kind.
static constexpr const char* kAssetDragDropType = "RAZOR3D_ASSET";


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
