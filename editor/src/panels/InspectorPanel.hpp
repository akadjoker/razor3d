#pragma once

#include "../EditorPanel.hpp"

// Property editor for Editor::selected(). Every Node3D gets a Transform
// section (position/rotation/scale, DragFloat3 via ImGuiPropertyGrid);
// a MeshInstance additionally gets a Material section (base_color,
// double_sided, unlit — see DrawMaterial()). Edits commit into the
// CommandStack the same way ViewportPanel's gizmo does (one command per
// completed edit, not per keystroke/drag-frame — see DrawTransform()'s use
// of ImGui::IsItemDeactivatedAfterEdit()).
class InspectorPanel : public EditorPanel
{
public:
    explicit InspectorPanel(Editor* editor) : EditorPanel("Inspector", editor) {}

    void OnImGui() override;

private:
    void DrawTransform(class Node3D* node);
    void DrawMaterial(class MeshInstance* mesh);
    void DrawMeshFlags(class MeshInstance* mesh);
    void DrawCamera(class Camera3D* camera);
    void DrawLight(class LightNode* light);
};
