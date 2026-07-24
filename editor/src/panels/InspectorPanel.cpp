#include "InspectorPanel.hpp"
#include "../Editor.hpp"
#include "../Command.hpp"
#include <imgui.h>
#include <ImGuiPropertyGrid.h>
#include <scene/Node3D.hpp>
#include <scene/MeshInstance.hpp>
#include <scene/Material.hpp>

// Undoable transform edit from a committed Inspector field (drag released
// / Enter pressed) — same shape as ViewportPanel.cpp's own TransformCommand
// but declared separately per-panel, not shared, per the plan's "one
// command struct per mutation kind, next to its own panel" rule.
struct InspectorTransformCommand : EditorCommand
{
    Node3D* node;
    Vec3 beforePos, beforeEuler, beforeScale;
    Vec3 afterPos, afterEuler, afterScale;
    void Apply(const Vec3& pos, const Vec3& euler, const Vec3& scale)
    {
        node->set_position(pos);
        node->set_euler(euler);
        node->set_scale(scale);
    }
    void Do() override { Apply(afterPos, afterEuler, afterScale); }
    void Undo() override { Apply(beforePos, beforeEuler, beforeScale); }
};

struct MaterialColorCommand : EditorCommand
{
    Material* material;
    Vec3 before, after;
    void Do() override { material->base_color = after; }
    void Undo() override { material->base_color = before; }
};

void InspectorPanel::DrawTransform(Node3D* node)
{
    if (!ImGuiPropertyGrid::Section("Transform")) return;

    Vec3 pos = node->get_position();
    Vec3 euler = node->get_euler() * (180.f / 3.14159265f); // degrees for display
    Vec3 scale = node->get_scale();

    // captured once per field the frame a drag/edit BEGINS, so the eventual
    // undo command spans the whole edit, not one step per intermediate value
    static Vec3 dragStartPos, dragStartEuler, dragStartScale;

    ImGuiPropertyGrid::Begin("transform_grid");

    ImGuiPropertyGrid::Label("Position");
    if (ImGui::IsItemActivated()) dragStartPos = pos;
    bool posEdited = ImGui::DragFloat3("##pos", &pos.x, 0.05f);
    if (posEdited) node->set_position(pos);
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        InspectorTransformCommand* cmd = new InspectorTransformCommand();
        cmd->node = node;
        cmd->beforePos = dragStartPos;
        cmd->beforeEuler = node->get_euler();
        cmd->beforeScale = node->get_scale();
        cmd->afterPos = pos;
        cmd->afterEuler = cmd->beforeEuler;
        cmd->afterScale = cmd->beforeScale;
        m_editor->commands().Execute(cmd);
    }

    ImGuiPropertyGrid::Label("Rotation");
    if (ImGui::IsItemActivated()) dragStartEuler = node->get_euler();
    bool rotEdited = ImGui::DragFloat3("##rot", &euler.x, 0.5f);
    if (rotEdited) node->set_euler(euler * (3.14159265f / 180.f));
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        InspectorTransformCommand* cmd = new InspectorTransformCommand();
        cmd->node = node;
        cmd->beforePos = node->get_position();
        cmd->beforeEuler = dragStartEuler;
        cmd->beforeScale = node->get_scale();
        cmd->afterPos = cmd->beforePos;
        cmd->afterEuler = node->get_euler();
        cmd->afterScale = cmd->beforeScale;
        m_editor->commands().Execute(cmd);
    }

    ImGuiPropertyGrid::Label("Scale");
    if (ImGui::IsItemActivated()) dragStartScale = scale;
    bool scaleEdited = ImGui::DragFloat3("##scale", &scale.x, 0.05f, 0.001f, 1000.f);
    if (scaleEdited) node->set_scale(scale);
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        InspectorTransformCommand* cmd = new InspectorTransformCommand();
        cmd->node = node;
        cmd->beforePos = node->get_position();
        cmd->beforeEuler = node->get_euler();
        cmd->beforeScale = dragStartScale;
        cmd->afterPos = cmd->beforePos;
        cmd->afterEuler = cmd->beforeEuler;
        cmd->afterScale = scale;
        m_editor->commands().Execute(cmd);
    }

    ImGuiPropertyGrid::End();
}

void InspectorPanel::DrawMaterial(MeshInstance* mesh)
{
    const std::vector<Material*>& mats = mesh->get_materials();
    if (mats.empty() || !mats[0]) return;
    Material* mat = mats[0];

    if (!ImGuiPropertyGrid::Section("Material")) return;

    ImGuiPropertyGrid::Begin("material_grid");

    static Vec3 colorDragStart;
    ImGuiPropertyGrid::Label("Base Color");
    if (ImGui::IsItemActivated()) colorDragStart = mat->base_color;
    bool colorEdited = ImGui::ColorEdit3("##basecolor", &mat->base_color.x,
                                         ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        MaterialColorCommand* cmd = new MaterialColorCommand();
        cmd->material = mat;
        cmd->before = colorDragStart;
        cmd->after = mat->base_color;
        m_editor->commands().Execute(cmd);
    }
    (void)colorEdited; // live-previewed via the ColorEdit3 call itself; command only records start/end

    ImGuiPropertyGrid::Checkbox("Double Sided", &mat->double_sided);
    ImGuiPropertyGrid::Checkbox("Unlit", &mat->unlit);

    ImGuiPropertyGrid::End();
}

void InspectorPanel::OnImGui()
{
    if (!ImGui::Begin(m_name.c_str(), &m_active))
    {
        ImGui::End();
        return;
    }

    Node* selNode = m_editor->selected();
    if (!selNode)
    {
        ImGui::TextDisabled("Nothing selected");
        ImGui::End();
        return;
    }

    ImGui::Text("%s", selNode->get_name().c_str());
    ImGui::Separator();

    if (Node3D* node3d = selNode->as<Node3D>())
        DrawTransform(node3d);

    if (MeshInstance* mesh = selNode->as<MeshInstance>())
        DrawMaterial(mesh);

    ImGui::End();
}
