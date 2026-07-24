#include "InspectorPanel.hpp"
#include "../Editor.hpp"
#include "../Command.hpp"
#include "../Project.hpp"
#include "../AssetImporter.hpp"
#include <imgui.h>
#include <ImGuiPropertyGrid.h>
#include <scene/Node3D.hpp>
#include <scene/MeshInstance.hpp>
#include <scene/Material.hpp>
#include <scene/Camera3D.hpp>
#include <scene/LightNode.hpp>
#include <scene/ReflectiveMaterial.hpp>
#include <scene/PBRMaterial.hpp>
#include <scene/AssetManager.hpp>
#include <coregl/gl_texture.hpp>
#include <cstdio>

// Combo of the project's imported texture assets (+ "None") — reverse-looks
// up texRef's current name by pointer scan (AssetManager has no
// pointer->name lookup) since that's all a handful of entries costs.
static bool DrawTextureCombo(Editor* editor, const char* label, gl::Texture*& texRef)
{
    Project* project = editor->project();

    std::string current = "None";
    if (texRef && project)
        for (const AssetEntry& e : project->assets())
            if (IsSupportedTextureFile(e.relativePath) &&
                assets::AssetManager::instance().getTexture(e.name.c_str()) == texRef)
            {
                current = e.name;
                break;
            }

    ImGuiPropertyGrid::Label(label);
    bool changed = false;
    if (ImGui::BeginCombo((std::string("##") + label).c_str(), current.c_str()))
    {
        if (ImGui::Selectable("None", texRef == nullptr))
        {
            texRef = nullptr;
            changed = true;
        }
        if (project)
            for (const AssetEntry& e : project->assets())
            {
                if (!IsSupportedTextureFile(e.relativePath)) continue;
                if (ImGui::Selectable(e.name.c_str(), current == e.name))
                {
                    texRef = assets::AssetManager::instance().getTexture(e.name.c_str());
                    changed = true;
                }
            }
        ImGui::EndCombo();
    }
    return changed;
}

// Constructs a fresh material of `kind`, carrying over the base fields
// every kind shares (color/flags/textures) — the old material object stays
// allocated (Scene owns it, frees it with everything else on scene
// teardown; there's no per-material "unown" API to give it back early).
static Material* SwitchMaterialKind(Editor* editor, Material* old, MaterialKind kind)
{
    if (old->kind == kind) return old;

    Material* fresh = nullptr;
    switch (kind)
    {
        case MaterialKind::Basic: fresh = editor->scene().own_material(new Material(old->base_color)); break;
        case MaterialKind::Reflective:
            fresh = editor->scene().own_material(new ReflectiveMaterial(old->base_color));
            break;
        case MaterialKind::PBR: fresh = editor->scene().own_material(new PBRMaterial(old->base_color)); break;
    }

    fresh->double_sided = old->double_sided;
    fresh->unlit = old->unlit;
    fresh->diffuse = old->diffuse;
    fresh->detail = old->detail;
    fresh->detail_scale = old->detail_scale;
    fresh->specular = old->specular;
    fresh->shininess = old->shininess;
    return fresh;
}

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
    if (mats.empty()) return;

    if (!ImGuiPropertyGrid::Section("Material")) return;

    static int slot = 0;
    if (mats.size() > 1)
    {
        if (slot >= (int)mats.size()) slot = 0;
        ImGuiPropertyGrid::Begin("material_slot_grid");
        ImGuiPropertyGrid::Label("Slot");
        if (ImGui::BeginCombo("##materialslot", ("Material " + std::to_string(slot)).c_str()))
        {
            for (int i = 0; i < (int)mats.size(); ++i)
                if (ImGui::Selectable(("Material " + std::to_string(i)).c_str(), i == slot)) slot = i;
            ImGui::EndCombo();
        }
        ImGuiPropertyGrid::End();
    }
    else
    {
        slot = 0;
    }

    Material* mat = mats[slot];
    if (!mat) return;

    ImGuiPropertyGrid::Begin("material_grid");

    static const char* kKindLabels[] = {"Basic", "Reflective", "PBR"};
    ImGuiPropertyGrid::Label("Kind");
    if (ImGui::BeginCombo("##materialkind", kKindLabels[(int)mat->kind]))
    {
        for (int i = 0; i < 3; ++i)
        {
            if (ImGui::Selectable(kKindLabels[i], (int)mat->kind == i))
            {
                Material* fresh = SwitchMaterialKind(m_editor, mat, (MaterialKind)i);
                if (fresh != mat)
                {
                    std::vector<Material*> newMats = mats;
                    newMats[slot] = fresh;
                    mesh->set_materials(newMats);
                    mat = fresh;
                }
            }
        }
        ImGui::EndCombo();
    }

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

    DrawTextureCombo(m_editor, "Diffuse Texture", mat->diffuse);
    DrawTextureCombo(m_editor, "Detail Texture", mat->detail);
    if (mat->detail)
    {
        ImGuiPropertyGrid::Label("Detail Scale");
        ImGui::DragFloat("##detailscale", &mat->detail_scale, 0.5f, 1.f, 200.f);
    }

    if (ReflectiveMaterial* refl = mat->as<ReflectiveMaterial>())
    {
        ImGuiPropertyGrid::Label("Reflectivity");
        ImGui::DragFloat("##reflectivity", &refl->reflectivity, 0.01f, 0.f, 1.f);
    }
    else if (PBRMaterial* pbr = mat->as<PBRMaterial>())
    {
        ImGuiPropertyGrid::Label("Metallic");
        ImGui::DragFloat("##metallic", &pbr->metallic, 0.01f, 0.f, 1.f);
        ImGuiPropertyGrid::Label("Roughness");
        ImGui::DragFloat("##roughness", &pbr->roughness, 0.01f, 0.f, 1.f);
        DrawTextureCombo(m_editor, "Normal Map", pbr->normal_map);
    }

    ImGuiPropertyGrid::End();
}

void InspectorPanel::DrawMeshFlags(MeshInstance* mesh)
{
    if (!ImGuiPropertyGrid::Section("Shadows")) return;

    ImGuiPropertyGrid::Begin("shadow_grid");
    ImGuiPropertyGrid::Checkbox("Cast Shadow", &mesh->cast_shadow);
    ImGuiPropertyGrid::End();
}

void InspectorPanel::DrawCamera(Camera3D* camera)
{
    if (!ImGuiPropertyGrid::Section("Camera")) return;

    ImGuiPropertyGrid::Begin("camera_grid");

    bool ortho = camera->get_projection_type() == Projection::Orthographic;
    if (ImGuiPropertyGrid::Checkbox("Orthographic", &ortho))
    {
        if (ortho) camera->set_orthographic(camera->get_ortho_size(), camera->get_near(), camera->get_far());
        else camera->set_perspective(camera->get_fov(), camera->get_near(), camera->get_far());
    }

    if (ortho)
    {
        float size = camera->get_ortho_size();
        ImGuiPropertyGrid::Label("Ortho Size");
        if (ImGui::DragFloat("##orthosize", &size, 0.1f, 0.01f, 10000.f))
            camera->set_orthographic(size, camera->get_near(), camera->get_far());
    }
    else
    {
        float fov = camera->get_fov();
        ImGuiPropertyGrid::Label("FOV");
        if (ImGui::DragFloat("##fov", &fov, 0.5f, 1.f, 179.f)) camera->set_fov(fov);
    }

    float nearPlane = camera->get_near();
    ImGuiPropertyGrid::Label("Near");
    bool clipChanged = ImGui::DragFloat("##near", &nearPlane, 0.01f, 0.001f, camera->get_far() - 0.001f);

    float farPlane = camera->get_far();
    ImGuiPropertyGrid::Label("Far");
    clipChanged |= ImGui::DragFloat("##far", &farPlane, 1.f, nearPlane + 0.001f, 100000.f);

    if (clipChanged) camera->set_clip(nearPlane, farPlane);

    ImGuiPropertyGrid::End();

    bool isActive = m_editor->scene().get_active_camera() == camera;
    if (isActive) ImGui::BeginDisabled();
    if (ImGui::Button("Set as Active Camera")) m_editor->scene().set_active_camera(camera);
    if (isActive) ImGui::EndDisabled();
    if (isActive)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("(active — drives the Game panel)");
    }
}

void InspectorPanel::DrawLight(LightNode* light)
{
    bool isSpot = light->get_type() == NT_SPOTLIGHT;
    if (!ImGuiPropertyGrid::Section(isSpot ? "Spot Light" : "Point Light")) return;

    ImGuiPropertyGrid::Begin("light_grid");

    ImGuiPropertyGrid::Label("Color");
    ImGui::ColorEdit3("##lightcolor", &light->color.x,
                      ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);

    ImGuiPropertyGrid::Label("Intensity");
    ImGui::DragFloat("##lightintensity", &light->intensity, 0.05f, 0.f, 50.f);

    if (PointLight* pl = light->as<PointLight>())
    {
        ImGuiPropertyGrid::Label("Range");
        ImGui::DragFloat("##lightrange", &pl->range, 0.5f, 0.1f, 1000.f);
    }
    else if (SpotLight* sl = light->as<SpotLight>())
    {
        ImGuiPropertyGrid::Label("Range");
        ImGui::DragFloat("##lightrange", &sl->range, 0.5f, 0.1f, 1000.f);

        float innerDeg = sl->inner_angle * (180.f / 3.14159265f);
        ImGuiPropertyGrid::Label("Inner Angle");
        if (ImGui::DragFloat("##innerangle", &innerDeg, 0.5f, 0.f, 89.f))
            sl->inner_angle = innerDeg * (3.14159265f / 180.f);

        float outerDeg = sl->outer_angle * (180.f / 3.14159265f);
        ImGuiPropertyGrid::Label("Outer Angle");
        if (ImGui::DragFloat("##outerangle", &outerDeg, 0.5f, innerDeg, 89.f))
            sl->outer_angle = outerDeg * (3.14159265f / 180.f);
    }

    ImGuiPropertyGrid::Checkbox("Cast Shadows", &light->cast_shadows);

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

    static Node* lastNode = nullptr;
    static char nameBuf[256];
    static char tagBuf[256];
    if (selNode != lastNode)
    {
        lastNode = selNode;
        std::snprintf(nameBuf, sizeof(nameBuf), "%s", selNode->get_name().c_str());
        std::snprintf(tagBuf, sizeof(tagBuf), "%s", selNode->tag.c_str());
    }

    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
    ImGui::InputText("##nodename", nameBuf, sizeof(nameBuf));
    if (ImGui::IsItemDeactivatedAfterEdit()) selNode->set_name(nameBuf);

    ImGui::SameLine();
    ImGui::TextUnformatted("Tag");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::InputText("##nodetag", tagBuf, sizeof(tagBuf));
    if (ImGui::IsItemDeactivatedAfterEdit()) selNode->tag = tagBuf;

    ImGui::Checkbox("Visible", &selNode->visible);
    ImGui::SameLine();
    ImGui::Checkbox("Active", &selNode->active);

    ImGui::Separator();

    if (Node3D* node3d = selNode->as<Node3D>())
        DrawTransform(node3d);

    if (Camera3D* camera = selNode->as<Camera3D>())
        DrawCamera(camera);

    if (LightNode* light = selNode->as<LightNode>())
        DrawLight(light);

    if (MeshInstance* mesh = selNode->as<MeshInstance>())
    {
        DrawMaterial(mesh);
        DrawMeshFlags(mesh);
    }

    ImGui::End();
}
