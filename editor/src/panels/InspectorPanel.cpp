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
#include <scene/LensFlareNode.hpp>
#include <scene/BillboardNode.hpp>
#include <scene/WaterNode.hpp>
#include <scene/OceanNode.hpp>
#include <scene/MirrorNode.hpp>
#include <scene/GrassSystemNode.hpp>
#include <scene/WayPointNode.hpp>
#include <scene/MorphMeshInstance.hpp>
#include <scene/TerrainNode.hpp>
#include <scene/TerrainLodNode.hpp>
#include <scene/InfiniteTerrainNode.hpp>
#include <scene/TiledTerrainNode.hpp>
#include <scene/TerrainPagingNode.hpp>
#include <scene/SkinnedMeshInstance.hpp>
#include <scene/SkinnedMesh.hpp>
#include <scene/AnimationClip.hpp>
#include <scene/ParticleSystemNode.hpp>
#include <scene/TreeSystemNode.hpp>
#include <scene/Behavior.hpp>
#include <scene/FreeFlyBehavior.hpp>
#include <scene/OrbitBehavior.hpp>
#include <scene/FollowBehavior.hpp>
#include <scene/OscillateBehavior.hpp>
#include <scene/RotatorBehavior.hpp>
#include <scene/MayaBehavior.hpp>
#include <scene/CharacterBehavior.hpp>
#include <scene/ReflectiveMaterial.hpp>
#include <scene/PBRMaterial.hpp>
#include <scene/AssetManager.hpp>
#include <scene/SceneSerializer.hpp>
#include <scene/MeshLoader.hpp>
#include <scene/LightmapBaker.hpp>
#include <scene/Pixmap.hpp>
#include <coregl/gl_texture.hpp>
#include <coregl/gl_log.hpp>
#include <cstdio>
#include <algorithm>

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

    // which slot is being edited below — driven by the Surfaces list when
    // there is one, otherwise by the plain combo further down
    static int slot = 0;

    const Mesh* geo = mesh->get_mesh();
    const std::vector<Surface>* surfaces = geo ? &geo->surfaces() : nullptr;

    if (surfaces && surfaces->size() > 1)
    {
        // one row per actual submesh, not per unique material — several
        // surfaces can point at the same slot, and picking either one
        // edits that shared Material below (same as two Unity submeshes
        // sharing one material asset). The Editor tracks the picked index
        // (reset to -1 whenever selection changes) so ViewportPanel can
        // draw that one surface's bounds highlighted.
        int surfaceIndex = m_editor->selected_surface();
        if (surfaceIndex < 0 || surfaceIndex >= (int)surfaces->size()) surfaceIndex = 0;
        ImGui::TextUnformatted("Surfaces");
        float listHeight = ImGui::GetTextLineHeightWithSpacing() * (float)std::min<size_t>(surfaces->size(), 6);
        if (ImGui::BeginListBox("##surfaces", ImVec2(-FLT_MIN, listHeight)))
        {
            for (int i = 0; i < (int)surfaces->size(); ++i)
            {
                const Surface& s = (*surfaces)[i];
                char label[64];
                std::snprintf(label, sizeof(label), "Surface %d  (%u tris, Material %d)", i, s.index_count / 3,
                              s.material_slot);
                if (ImGui::Selectable(label, i == surfaceIndex))
                {
                    m_editor->set_selected_surface(i);
                    slot = s.material_slot;
                }
            }
            ImGui::EndListBox();
        }
        slot = (*surfaces)[surfaceIndex].material_slot;
    }
    else if (mats.size() > 1)
    {
        // no per-surface breakdown to show (e.g. a hand-built Mesh with no
        // Surface data) but still more than one material slot — fall back
        // to a plain slot picker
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

    if (slot >= (int)mats.size()) slot = 0;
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

// Only shown once mesh->get_mesh()->has_lightmap_uvs() (a Blender-exported
// mesh with a lightmap UV2 layout — see the project's Blender addon,
// blender/io_h3d/). Computes AO + sun-visibility via LightmapBaker, saves
// the result as a project texture asset (AssetManager::loadTexture, so
// MeshLoader::save()'s own nameForTexture() lookup can find it), then
// re-saves the mesh itself through Editor::SaveMeshInstanceAsH3D (same
// path the AssetsPanel's own "Save as .h3d" action uses) so the bake
// survives a project reload.
void InspectorPanel::DrawLightmapBaker(MeshInstance* mesh)
{
    Mesh* m = mesh->get_mesh();
    if (!m || !m->has_lightmap_uvs()) return;

    // Sliced across frames via LightmapBakeJob::Step() (see its own doc
    // comment) instead of one blocking call or a background thread —
    // keeps the editor responsive without introducing this codebase's
    // first std::thread. `baking`/`job`/`bakingBaseName` persist across
    // frames the same way lastMesh/settings do everywhere else in this
    // file (function-local statics, not InspectorPanel members).
    static MeshInstance* lastMesh = nullptr;
    static LightmapBakeSettings settings;
    static LightmapBakeJob job;
    static bool baking = false;
    static std::string bakingBaseName;

    if (mesh != lastMesh && !baking)
    {
        lastMesh = mesh;
        settings = LightmapBakeSettings();
    }

    ImGui::SeparatorText("Lightmap Bake");

    if (baking)
    {
        ImGui::ProgressBar(job.progress(), ImVec2(-FLT_MIN, 0));
        if (!job.Step(8.f)) // ~half a 60fps frame's budget, leaves room for the rest of the UI
        {
            const std::vector<gl::u8>& pixels = job.Finish();
            Project* project = m_editor->project();
            if (!project)
            {
                gl::Log::Error("Bake Lightmap: no project open");
            }
            else
            {
                std::string texAssetName = project->AddAsset(bakingBaseName + "_lightmap.png");
                std::string texPath = project->asset_path(project->assets().back());

                scene::Pixmap pixmap(settings.resolution, settings.resolution, 4, (unsigned char*)pixels.data());
                if (!pixmap.save(texPath.c_str()))
                {
                    gl::Log::Error("Bake Lightmap: failed to write '%s'", texPath.c_str());
                    project->assets().pop_back();
                }
                else
                {
                    gl::Texture* lmTex =
                        assets::AssetManager::instance().loadTexture(texAssetName.c_str(), texPath.c_str());
                    for (Material* mat : mesh->get_materials())
                        if (mat) mat->lightmap = lmTex;
                    mesh->cast_shadow = false;

                    m_editor->SaveMeshInstanceAsH3D(mesh); // re-saves + reloads + re-points mesh->set_mesh()
                }
            }
            baking = false;
            lastMesh = nullptr; // mesh's underlying Mesh* just changed
        }
        return; // hide settings/button while a bake is in flight
    }

    ImGuiPropertyGrid::Begin("lightmap_bake_grid");
    ImGuiPropertyGrid::Label("Resolution");
    ImGui::DragInt("##lm_resolution", &settings.resolution, 16.f, 32, 4096);
    ImGuiPropertyGrid::Label("AO Samples");
    ImGui::DragInt("##lm_ao_samples", &settings.ao_samples, 1.f, 1, 256);
    ImGuiPropertyGrid::Label("AO Floor");
    ImGui::DragFloat("##lm_ao_floor", &settings.ao_floor, 0.01f, 0.f, 1.f);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Minimum brightness for fully-occluded corners — this bake has no\nindirect bounce, so 0 reads as flat black; raise this to fake some back in.");
    ImGuiPropertyGrid::End();

    if (ImGui::Button("Bake Lightmap", ImVec2(-FLT_MIN, 0)))
    {
        Vec3 sunDir = TimeOfDayToLightDir(m_editor->scene_settings().time_of_day);
        Vec3 ambient = m_editor->scene_settings().ambient_color;
        if (job.Begin(m_editor->scene(), mesh, sunDir, ambient, settings))
        {
            baking = true;
            bakingBaseName = !mesh->get_asset_name().empty()       ? mesh->get_asset_name()
                            : !mesh->get_primitive_name().empty() ? mesh->get_primitive_name()
                                                                    : mesh->get_name();
            if (bakingBaseName.empty()) bakingBaseName = "mesh";
        }
        else
        {
            gl::Log::Error("Bake Lightmap: failed to start (mesh has no lightmap UVs?)");
        }
    }
}

// Shown only while a MeshInstance has no mesh yet (e.g. freshly created via
// Hierarchy > Create > Special Nodes > Mesh Instance) — pick a shape, tweak
// its dimensions, Create builds the actual mesh. Once a mesh exists this
// whole block is gone (DrawMesh below doesn't call it any more), same
// effect as the Create button becoming permanently unusable, just without
// leaving dead disabled UI sitting around afterward. No re-parametrize-in-
// place for v1 — delete + recreate the node to change shape/dims later.
// Heightmap picker mirrors DrawPrimitiveCreator's own Heightfield case
// (project asset combo by relativePath) — separate function because
// TerrainNode's creation args (sx/sy/sz/texU/texV via load_heightmap())
// don't fit PrimitiveDims/CreatePrimitiveMeshAsset's shape at all, and
// blending the two would make DrawPrimitiveCreator harder to follow for
// both cases.
void InspectorPanel::DrawTerrainCreator(TerrainNode* terrain)
{
    static TerrainNode* lastTerrain = nullptr;
    static std::string heightmap;
    static float sx = 200.f, sy = 30.f, sz = 200.f, texU = 8.f, texV = 8.f;
    if (terrain != lastTerrain)
    {
        lastTerrain = terrain;
        heightmap.clear();
        sx = 200.f;
        sy = 30.f;
        sz = 200.f;
        texU = 8.f;
        texV = 8.f;
    }

    Project* project = m_editor->project();

    ImGuiPropertyGrid::Begin("terrain_creator_grid");
    ImGuiPropertyGrid::Label("Heightmap");
    std::string current = heightmap.empty() ? "None" : heightmap;
    if (ImGui::BeginCombo("##terrain_heightmap", current.c_str()))
    {
        if (project)
            for (const AssetEntry& e : project->assets())
            {
                if (!IsSupportedTextureFile(e.relativePath)) continue;
                if (ImGui::Selectable(e.relativePath.c_str(), heightmap == e.relativePath))
                    heightmap = e.relativePath;
            }
        ImGui::EndCombo();
    }
    ImGuiPropertyGrid::DragFloat("Width (X)", &sx, 1.f, 1.f, 100000.f);
    ImGuiPropertyGrid::DragFloat("Height (Y)", &sy, 0.5f, 0.f, 10000.f);
    ImGuiPropertyGrid::DragFloat("Depth (Z)", &sz, 1.f, 1.f, 100000.f);
    ImGuiPropertyGrid::DragFloat("Tex U Tiles", &texU, 0.1f, 0.01f, 1000.f);
    ImGuiPropertyGrid::DragFloat("Tex V Tiles", &texV, 0.1f, 0.01f, 1000.f);
    ImGuiPropertyGrid::End();

    bool canCreate = !heightmap.empty();
    if (!canCreate) ImGui::BeginDisabled();
    if (ImGui::Button("Create", ImVec2(-FLT_MIN, 0)))
    {
        terrain->load_heightmap(heightmap.c_str(), sx, sy, sz, texU, texV);
        lastTerrain = nullptr; // force the static state above to reset if this same instance is ever blank again
    }
    if (!canCreate) ImGui::EndDisabled();
    if (!canCreate && ImGui::IsItemHovered()) ImGui::SetTooltip("Pick a heightmap image first");
}

// Blank-state creator (same "picker + Create button" shape as
// DrawTerrainCreator) plus, once built, the height-paint brush that's the
// whole point of Phase 2 over plain TerrainNode — see the paint stroke
// handling in ViewportPanel.cpp. Material/texture editing is NOT here:
// TerrainLodNode is a MeshInstance, so the generic DrawMaterial/
// DrawMeshFlags calls in OnImGui already cover it once built.
void InspectorPanel::DrawTerrainLod(TerrainLodNode* lod)
{
    if (!ImGuiPropertyGrid::Section("Terrain (LOD)")) return;

    if (!lod->get_mesh())
    {
        static TerrainLodNode* lastLod = nullptr;
        static std::string heightmap;
        static float heightScale = 30.f;
        static int smoothFactor = 1;
        if (lod != lastLod)
        {
            lastLod = lod;
            heightmap.clear();
            heightScale = 30.f;
            smoothFactor = 1;
        }

        Project* project = m_editor->project();
        ImGuiPropertyGrid::Begin("terrainlod_creator_grid");
        ImGuiPropertyGrid::Label("Heightmap");
        std::string current = heightmap.empty() ? "None" : heightmap;
        if (ImGui::BeginCombo("##terrainlod_heightmap", current.c_str()))
        {
            if (project)
                for (const AssetEntry& e : project->assets())
                {
                    if (!IsSupportedTextureFile(e.relativePath)) continue;
                    if (ImGui::Selectable(e.relativePath.c_str(), heightmap == e.relativePath))
                        heightmap = e.relativePath;
                }
            ImGui::EndCombo();
        }
        ImGui::TextDisabled("Must be a SQUARE grayscale image (width == height)");
        ImGuiPropertyGrid::DragFloat("Height Scale", &heightScale, 0.5f, 0.01f, 10000.f);
        ImGuiPropertyGrid::DragInt("Smooth Passes", &smoothFactor, 1.f, 0, 20);
        ImGuiPropertyGrid::End();

        bool canCreate = !heightmap.empty();
        if (!canCreate) ImGui::BeginDisabled();
        if (ImGui::Button("Create", ImVec2(-FLT_MIN, 0)))
        {
            lod->load_heightmap(heightmap.c_str(), heightScale, smoothFactor);
            lastLod = nullptr;
        }
        if (!canCreate) ImGui::EndDisabled();
        if (!canCreate && ImGui::IsItemHovered()) ImGui::SetTooltip("Pick a heightmap image first");
        return;
    }

    ImGuiPropertyGrid::Begin("terrainlod_grid");
    float texScale = lod->texture_scale();
    if (ImGuiPropertyGrid::DragFloat("Texture Tiling", &texScale, 0.1f, 0.01f, 1000.f))
        lod->set_texture_scale(texScale);
    ImGui::Text("LOD triangles: %u / %u", lod->rendered_indices() / 3, lod->max_indices() / 3);
    ImGuiPropertyGrid::End();

    ImGui::Separator();

    bool painting = m_editor->terrainlod_paint_active();
    if (ImGui::Checkbox("Height Paint Mode", &painting)) m_editor->set_terrainlod_paint_active(painting);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("LMB raises, Shift+LMB lowers, Ctrl+LMB smooths — held continuously in the Viewport");

    if (painting)
    {
        ImGui::DragFloat("Brush Radius", &m_editor->terrainlod_brush_radius(), 0.2f, 0.5f, 2000.f);
        ImGui::DragFloat("Strength (per sec)", &m_editor->terrainlod_brush_strength(), 0.1f, 0.01f, 500.f);
        ImGui::DragInt("Smooth Iterations", &m_editor->terrainlod_smooth_iterations(), 1.f, 1, 20);
    }
}

// InfiniteTerrainNode is a Node3D, not a MeshInstance (its patches are
// child MeshInstances it manages itself) — no generic DrawMaterial section
// applies here, so material assignment gets its own small block below.
// visibleHalf/vertsPerPatch/patchWorld/heightmapWorld are creation-only
// (configure()'s own contract implies "set before the cache fills up" —
// changing patch size after patches are already cached would leave stale
// entries at the wrong world size) — shown only in the blank creator,
// same "delete + recreate to change" limit as a primitive shape.
void InspectorPanel::DrawInfiniteTerrain(InfiniteTerrainNode* inf)
{
    if (!ImGuiPropertyGrid::Section("Terrain (Infinite)")) return;

    if (!inf->has_terrain())
    {
        static InfiniteTerrainNode* lastInf = nullptr;
        static std::string heightmap;
        static float heightScale = 60.f, patchWorld = 64.f, heightmapWorld = 1024.f;
        static int visibleHalf = 6, vertsPerPatch = 33;
        if (inf != lastInf)
        {
            lastInf = inf;
            heightmap.clear();
            heightScale = 60.f;
            patchWorld = 64.f;
            heightmapWorld = 1024.f;
            visibleHalf = 6;
            vertsPerPatch = 33;
        }

        Project* project = m_editor->project();
        ImGuiPropertyGrid::Begin("infiniteterrain_creator_grid");
        ImGuiPropertyGrid::Label("Heightmap");
        std::string current = heightmap.empty() ? "None" : heightmap;
        if (ImGui::BeginCombo("##infterrain_heightmap", current.c_str()))
        {
            if (project)
                for (const AssetEntry& e : project->assets())
                {
                    if (!IsSupportedTextureFile(e.relativePath)) continue;
                    if (ImGui::Selectable(e.relativePath.c_str(), heightmap == e.relativePath))
                        heightmap = e.relativePath;
                }
            ImGui::EndCombo();
        }
        ImGui::TextDisabled("Should be tileable (seamless when repeated)");
        ImGuiPropertyGrid::DragFloat("Height Scale", &heightScale, 0.5f, 0.01f, 10000.f);
        ImGuiPropertyGrid::DragInt("Visible Half", &visibleHalf, 1.f, 1, 32);
        ImGuiPropertyGrid::DragInt("Verts / Patch", &vertsPerPatch, 2.f, 5, 129);
        ImGuiPropertyGrid::DragFloat("Patch World Size", &patchWorld, 1.f, 1.f, 10000.f);
        ImGuiPropertyGrid::DragFloat("Heightmap World Size", &heightmapWorld, 1.f, 1.f, 100000.f);
        ImGuiPropertyGrid::End();

        bool canCreate = !heightmap.empty();
        if (!canCreate) ImGui::BeginDisabled();
        if (ImGui::Button("Create", ImVec2(-FLT_MIN, 0)))
        {
            inf->load_base_heightmap(heightmap.c_str(), heightScale);
            inf->configure(visibleHalf, vertsPerPatch, patchWorld, heightmapWorld);
            lastInf = nullptr;
        }
        if (!canCreate) ImGui::EndDisabled();
        if (!canCreate && ImGui::IsItemHovered()) ImGui::SetTooltip("Pick a heightmap image first");
        return;
    }

    Material* mat = inf->get_material();
    if (!mat)
    {
        if (ImGui::Button("Create Material", ImVec2(-FLT_MIN, 0)))
            inf->set_material(m_editor->scene().create_material());
        return;
    }

    ImGuiPropertyGrid::Begin("infiniteterrain_grid");
    DrawTextureCombo(m_editor, "Diffuse Texture", mat->diffuse);
    DrawTextureCombo(m_editor, "Detail Texture", mat->detail);
    ImGuiPropertyGrid::DragFloat("Detail Scale", &mat->detail_scale, 0.5f, 0.01f, 1000.f);
    ImGuiPropertyGrid::End();
}

// hashed-color swatch per tile ID — no real atlas thumbnail extraction is
// wired up (would need reading the texture back from the GPU), so the
// palette/grid below distinguish tile IDs by a deterministic color instead
static ImU32 TileIdColor(int id)
{
    float hue = fmodf((float)id * 0.61803398875f, 1.f); // golden-ratio spacing, spreads adjacent IDs apart
    float r, g, b;
    ImGui::ColorConvertHSVtoRGB(hue, 0.55f, 0.85f, r, g, b);
    return IM_COL32((int)(r * 255), (int)(g * 255), (int)(b * 255), 255);
}

// Blank-state creator recreates the node in place at "Create" time (same
// shape as DrawGrassSystem's blade-type switch) since tilesInSide/
// tilesPerPatch/patchLen/defaultTile are all constructor-only params — no
// data to carry over yet since the node has no tilemap until this point.
// Once built: a hashed-color tile palette (see TileIdColor above) to pick
// the paint ID, and a canvas-based grid (ImDrawList rects, not one Button
// per cell — an actual widget per cell would be thousands of them on any
// map above a few dozen cells per side) painted by click-drag.
void InspectorPanel::DrawTiledTerrain(TiledTerrainNode* tiled)
{
    if (!ImGuiPropertyGrid::Section("Terrain (Tiled)")) return;

    if (!tiled->get_mesh())
    {
        static TiledTerrainNode* lastTiled = nullptr;
        static int mapW = 32, mapH = 32, tilesInSide = 8, tilesPerPatch = 1;
        static float patchLen = 1.f;
        static int defaultTile = 0;
        if (tiled != lastTiled)
        {
            lastTiled = tiled;
            mapW = 32;
            mapH = 32;
            tilesInSide = tiled->get_tiles_in_side();
            tilesPerPatch = tiled->get_tiles_per_patch();
            patchLen = tiled->get_patch_len();
            defaultTile = tiled->get_default_tile();
        }

        ImGuiPropertyGrid::Begin("tiledterrain_creator_grid");
        ImGuiPropertyGrid::DragInt("Map Width", &mapW, 1.f, 1, 256);
        ImGuiPropertyGrid::DragInt("Map Height", &mapH, 1.f, 1, 256);
        ImGuiPropertyGrid::DragInt("Tiles / Atlas Side", &tilesInSide, 1.f, 1, 32);
        ImGuiPropertyGrid::DragInt("Tiles / Patch", &tilesPerPatch, 1.f, 1, 64);
        ImGuiPropertyGrid::DragFloat("Patch Len (world units)", &patchLen, 0.1f, 0.01f, 1000.f);
        ImGuiPropertyGrid::DragInt("Default Tile", &defaultTile, 1.f, 0, tilesInSide * tilesInSide - 1);
        ImGuiPropertyGrid::End();

        if (ImGui::Button("Create", ImVec2(-FLT_MIN, 0)))
        {
            Vec3 pos = tiled->get_position(), euler = tiled->get_euler(), scale = tiled->get_scale();
            std::string name = tiled->get_name();
            Node* parent = tiled->get_parent();
            TiledTerrainNode* fresh = new TiledTerrainNode(tilesInSide, patchLen, tilesPerPatch,
                                                           (u8)defaultTile, name);
            fresh->set_position(pos);
            fresh->set_euler(euler);
            fresh->set_scale(scale);
            parent->remove_child(tiled);
            parent->add_child(fresh);
            std::vector<u8> data((size_t)mapW * mapH, (u8)defaultTile);
            fresh->load_tilemap((u32)mapW, (u32)mapH, data.data());
            m_editor->set_selected(fresh);
            delete tiled;
            lastTiled = nullptr;
        }
        return; // `tiled` may be dangling past the Create button above
    }

    int tilesInSide = tiled->get_tiles_in_side();
    static int paintTile = 0;
    if (paintTile >= tilesInSide * tilesInSide) paintTile = 0;

    ImGui::Text("Palette (%d tiles)", tilesInSide * tilesInSide);
    ImGui::BeginChild("##tile_palette", ImVec2(0, 60), true);
    const float swatch = 24.f;
    int itemsPerRow = std::max(1, (int)(ImGui::GetContentRegionAvail().x / (swatch + 4.f)));
    for (int i = 0; i < tilesInSide * tilesInSide; ++i)
    {
        ImGui::PushID(i);
        if (i % itemsPerRow != 0) ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, TileIdColor(i));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, TileIdColor(i));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, TileIdColor(i));
        if (ImGui::Button("##swatch", ImVec2(swatch, swatch))) paintTile = i;
        if (paintTile == i)
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), IM_COL32(255, 255, 255, 255), 0.f, 0, 2.f);
        }
        ImGui::PopStyleColor(3);
        ImGui::PopID();
    }
    ImGui::EndChild();

    u32 mapW = tiled->get_map_w(), mapH = tiled->get_map_h();
    const float cell = mapW > 96 || mapH > 96 ? 4.f : (mapW > 48 || mapH > 48 ? 8.f : 14.f);
    ImVec2 canvasPos = ImGui::GetCursorScreenPos();
    ImVec2 canvasSize(mapW * cell, mapH * cell);
    ImGui::InvisibleButton("##tile_canvas", canvasSize);
    bool canvasHovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y),
                      IM_COL32(20, 20, 20, 255));
    for (u32 z = 0; z < mapH; ++z)
        for (u32 x = 0; x < mapW; ++x)
        {
            ImVec2 p0(canvasPos.x + x * cell, canvasPos.y + z * cell);
            dl->AddRectFilled(p0, ImVec2(p0.x + cell - 1.f, p0.y + cell - 1.f), TileIdColor(tiled->get_tile(x, z)));
        }

    if (canvasHovered && ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        ImVec2 mouse = ImGui::GetMousePos();
        int cx = (int)((mouse.x - canvasPos.x) / cell), cz = (int)((mouse.y - canvasPos.y) / cell);
        if (cx >= 0 && cx < (int)mapW && cz >= 0 && cz < (int)mapH &&
            tiled->get_tile((u32)cx, (u32)cz) != (u8)paintTile)
            tiled->set_tile((u32)cx, (u32)cz, (u8)paintTile);
    }
    ImGui::TextDisabled("Click-drag to paint — %u x %u cells", mapW, mapH);
}

// No blank/Create gate like the other terrain types — a fresh
// TerrainPagingNode already streams flat pages once it has a Material
// (see set_texture()) and a camera (wired for every TerrainPagingNode in
// the scene by SceneRenderer::update_terrain_cameras(), called from both
// ViewportPanel/GamePanel), matching its own header's "procedural
// function or heightmap sampler... without one the world is infinite".
// Splat texture layers (set_layer()/set_blend_function()) are NOT
// exposed here — that needs its own multi-layer UI and is scoped with
// the rest of the "bigger" terrain work, same deferral as Particle's
// affector list.
void InspectorPanel::DrawTerrainPaging(TerrainPagingNode* paging)
{
    if (!ImGuiPropertyGrid::Section("Terrain (Paging)")) return;

    ImGui::Text("Pages resident: %d  (built total: %d)", paging->page_count(), paging->pages_built_total());

    if (ImGuiPropertyGrid::Section("Extent"))
    {
        bool bounded = paging->bounded();
        if (ImGui::Checkbox("Bounded", &bounded))
        {
            if (bounded) paging->set_extent(paging->extent_min_x(), paging->extent_min_y(),
                                            paging->extent_max_x(), paging->extent_max_y());
            else paging->set_infinite();
        }
        if (bounded)
        {
            int minX = paging->extent_min_x(), minY = paging->extent_min_y();
            int maxX = paging->extent_max_x(), maxY = paging->extent_max_y();
            ImGuiPropertyGrid::Begin("paging_extent_grid");
            bool changed = ImGuiPropertyGrid::DragInt("Min X", &minX, 1.f, -100000, 100000);
            changed |= ImGuiPropertyGrid::DragInt("Min Y", &minY, 1.f, -100000, 100000);
            changed |= ImGuiPropertyGrid::DragInt("Max X", &maxX, 1.f, -100000, 100000);
            changed |= ImGuiPropertyGrid::DragInt("Max Y", &maxY, 1.f, -100000, 100000);
            ImGuiPropertyGrid::End();
            if (changed) paging->set_extent(minX, minY, std::max(minX, maxX), std::max(minY, maxY));
        }
    }

    if (ImGuiPropertyGrid::Section("Paging"))
    {
        ImGuiPropertyGrid::Begin("paging_grid");
        int pageSize = paging->page_size();
        if (ImGuiPropertyGrid::DragInt("Page Size (2^n+1)", &pageSize, 2.f, 17, 257))
            paging->set_page_size(pageSize);
        float cellSize = paging->cell_size();
        if (ImGuiPropertyGrid::DragFloat("Cell Size", &cellSize, 1.f, 1.f, 100000.f))
            paging->set_cell_size(cellSize);
        float loadR = paging->load_radius(), holdR = paging->hold_radius();
        bool radiiChanged = ImGuiPropertyGrid::DragFloat("Load Radius", &loadR, 1.f, 1.f, 1000000.f);
        radiiChanged |= ImGuiPropertyGrid::DragFloat("Hold Radius", &holdR, 1.f, 1.f, 1000000.f);
        if (radiiChanged)
        {
            paging->set_load_radius(loadR);
            paging->set_hold_radius(std::max(holdR, loadR));
        }
        bool prewarm = paging->prewarm();
        if (ImGuiPropertyGrid::Checkbox("Prewarm", &prewarm)) paging->set_prewarm(prewarm);
        float maxPixelError = paging->max_pixel_error();
        if (ImGuiPropertyGrid::DragFloat("Max Pixel Error", &maxPixelError, 0.1f, 0.1f, 50.f))
            paging->set_max_pixel_error(maxPixelError);
        bool debugColors = paging->debug_colors();
        if (ImGuiPropertyGrid::Checkbox("Debug Colors", &debugColors)) paging->set_debug_colors(debugColors);
        ImGuiPropertyGrid::End();
    }

    if (ImGuiPropertyGrid::Section("Heightmap"))
    {
        static TerrainPagingNode* lastPaging = nullptr;
        static std::string heightmap;
        static float minHeight = 0.f, maxHeight = 100.f;
        if (paging != lastPaging)
        {
            lastPaging = paging;
            heightmap = paging->heightmap_path();
            minHeight = paging->heightmap_min_height();
            maxHeight = paging->heightmap_max_height();
        }

        Project* project = m_editor->project();
        ImGuiPropertyGrid::Begin("paging_heightmap_grid");
        ImGuiPropertyGrid::Label("Heightmap");
        std::string current = heightmap.empty() ? "None (flat/procedural)" : heightmap;
        if (ImGui::BeginCombo("##paging_heightmap", current.c_str()))
        {
            if (project)
                for (const AssetEntry& e : project->assets())
                {
                    if (!IsSupportedTextureFile(e.relativePath)) continue;
                    if (ImGui::Selectable(e.relativePath.c_str(), heightmap == e.relativePath))
                        heightmap = e.relativePath;
                }
            ImGui::EndCombo();
        }
        ImGuiPropertyGrid::DragFloat("Min Height", &minHeight, 0.5f, -10000.f, 10000.f);
        ImGuiPropertyGrid::DragFloat("Max Height", &maxHeight, 0.5f, -10000.f, 10000.f);
        ImGuiPropertyGrid::End();

        bool canApply = !heightmap.empty();
        if (!canApply) ImGui::BeginDisabled();
        if (ImGui::Button("Apply Heightmap", ImVec2(-FLT_MIN, 0)))
            paging->set_heightmap(heightmap.c_str(), minHeight, maxHeight);
        if (!canApply) ImGui::EndDisabled();
        if (!canApply && ImGui::IsItemHovered()) ImGui::SetTooltip("Pick a heightmap image first");
    }

    if (ImGuiPropertyGrid::Section("Texture"))
    {
        gl::Texture* diffuse = paging->diffuse_texture();
        gl::Texture* detail = paging->detail_texture();
        float detailScale = paging->detail_scale();
        ImGuiPropertyGrid::Begin("paging_texture_grid");
        bool texChanged = DrawTextureCombo(m_editor, "Diffuse Texture", diffuse);
        texChanged |= DrawTextureCombo(m_editor, "Detail Texture", detail);
        texChanged |= ImGuiPropertyGrid::DragFloat("Detail Scale", &detailScale, 0.5f, 0.01f, 1000.f);
        ImGuiPropertyGrid::End();
        if (texChanged) paging->set_texture(diffuse, detail, detailScale);
    }

    if (ImGuiPropertyGrid::Section("Fog", false))
    {
        bool fogOn = paging->fog_enabled();
        if (ImGui::Checkbox("Enabled", &fogOn)) paging->set_fog(fogOn);
        if (fogOn)
        {
            Vec3 color = paging->fog_color();
            ImGuiPropertyGrid::Begin("paging_fog_grid");
            ImGuiPropertyGrid::Label("Color");
            bool colorChanged = ImGui::ColorEdit3("##pagingfogcolor", &color.x);
            float start = paging->fog_start(), end = paging->fog_end();
            bool rangeChanged = ImGuiPropertyGrid::DragFloat("Start", &start, 1.f, 0.f, 1000000.f);
            rangeChanged |= ImGuiPropertyGrid::DragFloat("End", &end, 1.f, 0.f, 1000000.f);
            ImGuiPropertyGrid::End();
            if (colorChanged) paging->set_fog_color(color.x, color.y, color.z);
            if (rangeChanged) paging->set_fog_range(start, std::max(start + 1.f, end));
        }
    }
}

void InspectorPanel::DrawPrimitiveCreator(MeshInstance* mesh)
{
    static const char* kShapeLabels[] = {"Cube",    "Sphere", "Plane",  "Cylinder",
                                         "Cone",    "Capsule", "Torus", "Heightfield"};
    static const PrimitiveType kShapeTypes[] = {
        PrimitiveType::Cube,     PrimitiveType::Sphere, PrimitiveType::Plane,      PrimitiveType::Cylinder,
        PrimitiveType::Cone,     PrimitiveType::Capsule, PrimitiveType::Torus,     PrimitiveType::Heightfield};
    const int kShapeCount = 8;

    static MeshInstance* lastMesh = nullptr;
    static int shapeIndex = 0;
    static PrimitiveDims dims;
    if (mesh != lastMesh)
    {
        lastMesh = mesh;
        shapeIndex = 0;
        dims = DefaultPrimitiveDims(kShapeTypes[shapeIndex]);
    }

    Project* project = m_editor->project();

    ImGuiPropertyGrid::Begin("primitive_creator_grid");
    ImGuiPropertyGrid::Label("Shape");
    if (ImGui::BeginCombo("##shape", kShapeLabels[shapeIndex]))
    {
        for (int i = 0; i < kShapeCount; ++i)
            if (ImGui::Selectable(kShapeLabels[i], i == shapeIndex))
            {
                shapeIndex = i;
                dims = DefaultPrimitiveDims(kShapeTypes[i]); // fresh defaults, incl. segment counts, per shape
            }
        ImGui::EndCombo();
    }

    PrimitiveType type = kShapeTypes[shapeIndex];
    switch (type)
    {
        case PrimitiveType::Cube:
            ImGuiPropertyGrid::DragFloat("Width", &dims.x, 0.05f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragFloat("Height", &dims.y, 0.05f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragFloat("Depth", &dims.z, 0.05f, 0.01f, 1000.f);
            break;
        case PrimitiveType::Sphere:
            ImGuiPropertyGrid::DragFloat("Radius", &dims.x, 0.05f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragInt("Rings", &dims.segments_a, 0.2f, 3, 128);
            ImGuiPropertyGrid::DragInt("Slices", &dims.segments_b, 0.2f, 3, 128);
            break;
        case PrimitiveType::Plane:
            ImGuiPropertyGrid::DragFloat("Width", &dims.x, 0.05f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragFloat("Depth", &dims.y, 0.05f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragFloat("UV Tiles", &dims.uv_tiles, 0.1f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragInt("Segments X", &dims.segments_a, 0.2f, 1, 256);
            ImGuiPropertyGrid::DragInt("Segments Z", &dims.segments_b, 0.2f, 1, 256);
            break;
        case PrimitiveType::Cylinder:
        case PrimitiveType::Cone:
            ImGuiPropertyGrid::DragFloat("Radius", &dims.x, 0.05f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragFloat("Height", &dims.y, 0.05f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragInt("Slices", &dims.segments_b, 0.2f, 3, 128);
            break;
        case PrimitiveType::Capsule:
            ImGuiPropertyGrid::DragFloat("Radius", &dims.x, 0.05f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragFloat("Height", &dims.y, 0.05f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragInt("Rings", &dims.segments_a, 0.2f, 2, 128);
            ImGuiPropertyGrid::DragInt("Slices", &dims.segments_b, 0.2f, 3, 128);
            break;
        case PrimitiveType::Torus:
            ImGuiPropertyGrid::DragFloat("Major Radius", &dims.x, 0.05f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragFloat("Minor Radius", &dims.y, 0.05f, 0.01f, 1000.f);
            ImGuiPropertyGrid::DragInt("Major Segments", &dims.segments_a, 0.2f, 3, 128);
            ImGuiPropertyGrid::DragInt("Minor Segments", &dims.segments_b, 0.2f, 3, 128);
            break;
        case PrimitiveType::Heightfield:
        {
            ImGuiPropertyGrid::Label("Heightmap");
            std::string current = dims.heightmap.empty() ? "None" : dims.heightmap;
            if (ImGui::BeginCombo("##heightmap", current.c_str()))
            {
                if (project)
                    for (const AssetEntry& e : project->assets())
                    {
                        if (!IsSupportedTextureFile(e.relativePath)) continue;
                        if (ImGui::Selectable(e.relativePath.c_str(), dims.heightmap == e.relativePath))
                            dims.heightmap = e.relativePath;
                    }
                ImGui::EndCombo();
            }
            ImGuiPropertyGrid::DragFloat("Cell Size", &dims.x, 0.01f, 0.001f, 100.f);
            ImGuiPropertyGrid::DragFloat("Height Scale", &dims.height_scale, 0.1f, 0.f, 1000.f);
            ImGuiPropertyGrid::DragFloat("UV Tiles", &dims.uv_tiles, 0.1f, 0.01f, 1000.f);
            break;
        }
    }
    ImGuiPropertyGrid::End();

    // a Heightfield with no image picked has nothing to build from —
    // CreatePrimitiveMeshAsset would just fail and log an error, so catch
    // it here instead and tell the user why the button won't do anything
    bool canCreate = type != PrimitiveType::Heightfield || !dims.heightmap.empty();
    if (!canCreate) ImGui::BeginDisabled();
    if (ImGui::Button("Create", ImVec2(-FLT_MIN, 0)))
    {
        m_editor->CreatePrimitiveOnInstance(mesh, type, dims);
        lastMesh = nullptr; // force the static state above to reset if this same instance is ever blank again
    }
    if (!canCreate) ImGui::EndDisabled();
    if (!canCreate && ImGui::IsItemHovered()) ImGui::SetTooltip("Pick a heightmap image first");
}

// Lets a MeshInstance be reassigned to a different imported mesh asset after
// creation (mirrors DrawTextureCombo) — primitives (empty asset_name) show
// as "Primitive: <name>" and aren't in the combo, only imported assets are
void InspectorPanel::DrawMesh(MeshInstance* mesh)
{
    if (!ImGuiPropertyGrid::Section("Mesh")) return;

    // Terrain isn't a project asset or a swappable primitive shape — it'd
    // just silently replace the terrain's own procedural mesh with
    // whatever the Asset combo below picks. TerrainNode has its own
    // ClassType (unlike MorphMeshInstance), so as<T>() is safe here.
    if (TerrainNode* terrain = mesh->as<TerrainNode>())
    {
        if (!terrain->get_mesh()) DrawTerrainCreator(terrain);
        return;
    }

    // TerrainLodNode/TiledTerrainNode own this whole Inspector section
    // themselves (DrawTerrainLod/DrawTiledTerrain, called directly from
    // OnImGui's dispatch chain like DrawGrassSystem) — same "not a
    // swappable asset" reasoning as TerrainNode above, plus each needs its
    // own Paint/tile-edit controls this generic Mesh section has no room
    // for. Skip drawing anything here so the two sections don't fight
    // over the same space.
    if (mesh->as<TerrainLodNode>() || mesh->as<TiledTerrainNode>()) return;

    if (!mesh->get_mesh())
    {
        DrawPrimitiveCreator(mesh);
        ImGui::Separator();
    }

    Project* project = m_editor->project();

    std::string current = mesh->get_asset_name().empty()
        ? (mesh->get_primitive_name().empty() ? "None" : "Primitive: " + mesh->get_primitive_name())
        : mesh->get_asset_name();

    ImGuiPropertyGrid::Begin("mesh_grid");
    ImGuiPropertyGrid::Label("Asset");
    if (ImGui::BeginCombo("##mesh_asset", current.c_str()))
    {
        if (project)
            for (const AssetEntry& e : project->assets())
            {
                if (!IsSupportedMeshFile(e.relativePath)) continue;
                if (ImGui::Selectable(e.name.c_str(), mesh->get_asset_name() == e.name))
                {
                    Mesh* m = assets::AssetManager::instance().getMesh(e.name.c_str());
                    if (m)
                    {
                        mesh->set_mesh(m);
                        mesh->set_asset_name(e.name);
                        mesh->set_primitive_name(std::string());
                    }
                }
            }
        ImGui::EndCombo();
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

void InspectorPanel::DrawBillboard(BillboardNode* bb)
{
    if (!ImGuiPropertyGrid::Section("Billboard")) return;

    ImGuiPropertyGrid::Begin("billboard_grid");

    DrawTextureCombo(m_editor, "Texture", bb->texture);

    Vec2 size = bb->get_size();
    bool sizeChanged = ImGuiPropertyGrid::DragFloat("Width", &size.x, 0.05f, 0.01f, 1000.f);
    sizeChanged |= ImGuiPropertyGrid::DragFloat("Height", &size.y, 0.05f, 0.01f, 1000.f);
    if (sizeChanged) bb->set_size(size);

    Vec4 color = bb->get_color();
    ImGuiPropertyGrid::Label("Color");
    if (ImGui::ColorEdit4("##bbcolor", &color.x,
                          ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel))
        bb->set_color(color);

    static const char* kViewModes[] = {"Free", "Upright", "Fixed"};
    int viewMode = (int)bb->view_mode();
    ImGuiPropertyGrid::Label("View Mode");
    if (ImGui::Combo("##bbviewmode", &viewMode, kViewModes, 3)) bb->set_view_mode((BillboardViewMode)viewMode);

    static const char* kBlendModes[] = {"Alpha", "Additive", "Multiply", "Screen"};
    int blend = (int)bb->blend;
    ImGuiPropertyGrid::Label("Blend");
    if (ImGui::Combo("##bbblend", &blend, kBlendModes, 4)) bb->blend = (ParticleBlendMode)blend;

    ImGuiPropertyGrid::Checkbox("Depth Test", &bb->depthTest);

    ImGuiPropertyGrid::End();

    // atlas rect/flip-book animation (set_uv_rect/set_atlas_grid/
    // set_animated_grid) isn't exposed yet — a full-texture quad is the
    // whole v1 scope, same "simple" framing as DrawLensFlare below
}

// OceanNode is-a WaterNode (see OceanNode.hpp) — dispatch on the exact
// node type (get_type(), not as<>()) so a plain Water doesn't also match
// here and vice versa, same idea as SceneSerializer::SaveNode.
void InspectorPanel::DrawWater(WaterNode* water)
{
    bool isOcean = water->get_type() == NT_OCEAN;
    if (!ImGuiPropertyGrid::Section(isOcean ? "Ocean" : "Water")) return;

    ImGuiPropertyGrid::Begin("water_grid");

    float size = water->get_size();
    if (ImGuiPropertyGrid::DragFloat("Size (half-extent)", &size, 0.5f, 1.f, 10000.f)) water->set_size(size);

    if (!isOcean)
    {
        Vec3 color = water->water_color;
        ImGuiPropertyGrid::Label("Water Color");
        if (ImGui::ColorEdit3("##watercolor", &color.x,
                              ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel))
            water->water_color = color;
        ImGuiPropertyGrid::DragFloat("Wave Speed", &water->wave_speed, 0.001f, 0.f, 1.f);
        ImGuiPropertyGrid::DragFloat("Distortion", &water->distortion, 0.001f, 0.f, 1.f);
        ImGuiPropertyGrid::DragFloat("Wave Tiling", &water->wave_tiling, 0.1f, 0.1f, 100.f);
        ImGuiPropertyGrid::DragFloat("Color Mix", &water->color_mix, 0.01f, 0.f, 1.f);
    }
    else
    {
        OceanNode* ocean = static_cast<OceanNode*>(water);
        Vec4 color = ocean->ocean_color;
        ImGuiPropertyGrid::Label("Ocean Color");
        if (ImGui::ColorEdit3("##oceancolor", &color.x,
                              ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel))
        {
            color.w = ocean->ocean_color.w;
            ocean->ocean_color = color;
        }
        ImGuiPropertyGrid::DragFloat("Color Blend", &ocean->color_blend, 0.01f, 0.f, 1.f);
        ImGuiPropertyGrid::DragFloat("Bump Strength", &ocean->bump_strength, 0.001f, 0.f, 1.f);
        ImGuiPropertyGrid::DragFloat("Bump UV Scale", &ocean->bump_uv_scale, 0.1f, 0.1f, 200.f);
        ImGuiPropertyGrid::DragFloat("Wind Force", &ocean->wind_force, 0.001f, 0.f, 1.f);
        ImGuiPropertyGrid::Label("Wind Dir");
        ImGui::DragFloat2("##winddir", &ocean->wind_dir.x, 0.01f);
        ImGuiPropertyGrid::DragFloat("Depth Scale", &ocean->depth_scale, 0.5f, 0.1f, 1000.f);
        ImGuiPropertyGrid::DragFloat("Shore Fade", &ocean->shore_fade, 0.05f, 0.f, 50.f);
        ImGuiPropertyGrid::DragFloat("Foam Range", &ocean->foam_range, 0.1f, 0.f, 100.f);
        ImGuiPropertyGrid::DragFloat("Foam Scale", &ocean->foam_scale, 0.001f, 0.001f, 5.f);
        ImGuiPropertyGrid::DragFloat("Foam Speed", &ocean->foam_speed, 0.001f, 0.f, 1.f);
        ImGuiPropertyGrid::DragFloat("Foam Intensity", &ocean->foam_intensity, 0.01f, 0.f, 1.f);
        ImGuiPropertyGrid::DragInt("Grid Resolution", &ocean->grid_resolution, 1.f, 8, 512);

        DrawTextureCombo(m_editor, "Bump Texture", ocean->bump);
        DrawTextureCombo(m_editor, "Foam Texture", ocean->foam);

        // 4 Gerstner waves (dir x, dir y, steepness, wavelength) — exposed
        // as a raw Vec4 each, matching OceanNode.hpp's own field comments;
        // no per-field labels beyond that, this is already a lot of knobs
        ImGuiPropertyGrid::Label("Wave 1 (dir.x/dir.y/steep/len)");
        ImGui::DragFloat4("##wave1", &ocean->wave1.x, 0.05f);
        ImGuiPropertyGrid::Label("Wave 2");
        ImGui::DragFloat4("##wave2", &ocean->wave2.x, 0.05f);
        ImGuiPropertyGrid::Label("Wave 3");
        ImGui::DragFloat4("##wave3", &ocean->wave3.x, 0.05f);
        ImGuiPropertyGrid::Label("Wave 4");
        ImGui::DragFloat4("##wave4", &ocean->wave4.x, 0.05f);
        ImGuiPropertyGrid::DragFloat("Wave Height", &ocean->wave_height, 0.005f, 0.f, 2.f);
    }

    ImGuiPropertyGrid::End();
}

void InspectorPanel::DrawGrassSystem(GrassSystemNode* grass)
{
    if (!ImGuiPropertyGrid::Section("Grass System")) return;

    ImGuiPropertyGrid::Begin("grass_grid");

    DrawTextureCombo(m_editor, "Texture", grass->texture);

    static const char* kGrassTypes[] = {"Single", "Cross", "TriCross"};
    int grassType = (int)grass->grass_type();
    ImGuiPropertyGrid::Label("Blade Type");
    if (ImGui::Combo("##grasstype", &grassType, kGrassTypes, 3))
    {
        // GrassSystemNode has no setter — recreate in place with the same
        // clumps, same "no in-place shape switch" limit as a primitive
        // MeshInstance (see DrawPrimitiveCreator)
        GrassSystemNode* fresh =
            new GrassSystemNode(grass->get_name(), grass->max_clumps(), (GrassSystemNode::GrassType)grassType);
        fresh->set_clumps(grass->clumps());
        fresh->texture = grass->texture;
        fresh->set_wind(grass->wind_dir(), grass->wind_strength(), grass->wind_speed());
        fresh->set_cutout(grass->cutout());
        fresh->set_light(grass->light_dir(), grass->light_color(), grass->ambient());
        fresh->build();
        fresh->set_position(grass->get_position());
        fresh->set_euler(grass->get_euler());
        fresh->set_scale(grass->get_scale());
        Node* parent = grass->get_parent();
        parent->remove_child(grass);
        parent->add_child(fresh);
        m_editor->set_selected(fresh);
        delete grass;
        return; // `grass` is dangling past this point
    }

    Vec3 windDir = grass->wind_dir();
    ImGuiPropertyGrid::Label("Wind Dir");
    bool windChanged = ImGui::DragFloat3("##grasswinddir", &windDir.x, 0.01f);
    float windStrength = grass->wind_strength(), windSpeed = grass->wind_speed();
    windChanged |= ImGuiPropertyGrid::DragFloat("Wind Strength", &windStrength, 0.005f, 0.f, 5.f);
    windChanged |= ImGuiPropertyGrid::DragFloat("Wind Speed", &windSpeed, 0.05f, 0.f, 20.f);
    if (windChanged) grass->set_wind(windDir, windStrength, windSpeed);

    float cutout = grass->cutout();
    if (ImGuiPropertyGrid::DragFloat("Cutout", &cutout, 0.01f, 0.f, 1.f)) grass->set_cutout(cutout);

    ImGuiPropertyGrid::End();

    ImGui::Text("Clumps: %d /", (int)grass->clumps().size());
    ImGui::SameLine();
    int maxClumps = grass->max_clumps();
    ImGui::SetNextItemWidth(80);
    if (ImGui::DragInt("Max##maxclumps", &maxClumps, 5.f, (int)grass->clumps().size(), 200000))
        grass->set_max_clumps(maxClumps);
    ImGui::SameLine();
    if (ImGui::Button("Clear")) { grass->clear(); grass->build(); }

    ImGui::Separator();

    bool painting = m_editor->grass_paint_active();
    if (ImGui::Checkbox("Paint Mode", &painting)) m_editor->set_grass_paint_active(painting);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Hold Left Mouse in the Viewport to scatter clumps under the brush");

    if (painting)
    {
        ImGui::DragFloat("Brush Radius", &m_editor->grass_brush_radius(), 0.1f, 0.1f, 200.f);
        ImGui::DragFloat("Density (per tick)", &m_editor->grass_brush_density(), 0.2f, 1.f, 200.f);
        ImGui::DragFloat("Min Size", &m_editor->grass_brush_min_size(), 0.02f, 0.05f, 20.f);
        ImGui::DragFloat("Max Size", &m_editor->grass_brush_max_size(), 0.02f, 0.05f, 20.f);
        if (m_editor->grass_brush_max_size() < m_editor->grass_brush_min_size())
            m_editor->grass_brush_max_size() = m_editor->grass_brush_min_size();
    }
}

// Same overall shape as DrawGrassSystem above (both are static-mesh
// billboard batches with a paint-mode brush) — the one addition is the
// atlas grid: designed for one texture holding 4+ tree sprites (see
// TreeSystemNode's own header comment), so both the grid layout and, while
// painting, which cell new trees sample need their own controls.
void InspectorPanel::DrawTreeSystem(TreeSystemNode* trees)
{
    if (!ImGuiPropertyGrid::Section("Tree System")) return;

    ImGuiPropertyGrid::Begin("tree_grid");

    DrawTextureCombo(m_editor, "Texture", trees->texture);

    int atlasCols = trees->atlas_cols(), atlasRows = trees->atlas_rows();
    bool atlasChanged = ImGuiPropertyGrid::DragInt("Atlas Cols", &atlasCols, 1.f, 1, 32);
    atlasChanged |= ImGuiPropertyGrid::DragInt("Atlas Rows", &atlasRows, 1.f, 1, 32);
    if (atlasChanged) trees->set_atlas_grid(atlasCols, atlasRows);

    Vec3 windDir = trees->wind_dir();
    ImGuiPropertyGrid::Label("Wind Dir");
    bool windChanged = ImGui::DragFloat3("##treewinddir", &windDir.x, 0.01f);
    float windStrength = trees->wind_strength(), windSpeed = trees->wind_speed();
    windChanged |= ImGuiPropertyGrid::DragFloat("Wind Strength", &windStrength, 0.005f, 0.f, 5.f);
    windChanged |= ImGuiPropertyGrid::DragFloat("Wind Speed", &windSpeed, 0.05f, 0.f, 20.f);
    if (windChanged) trees->set_wind(windDir, windStrength, windSpeed);

    float cutout = trees->cutout();
    if (ImGuiPropertyGrid::DragFloat("Cutout", &cutout, 0.01f, 0.f, 1.f)) trees->set_cutout(cutout);

    ImGuiPropertyGrid::End();

    ImGui::Text("Trees: %d /", (int)trees->trees().size());
    ImGui::SameLine();
    int maxTrees = trees->max_trees();
    ImGui::SetNextItemWidth(80);
    if (ImGui::DragInt("Max##maxtrees", &maxTrees, 5.f, (int)trees->trees().size(), 200000))
        trees->set_max_trees(maxTrees);
    ImGui::SameLine();
    if (ImGui::Button("Clear")) { trees->clear(); trees->build(); }

    ImGui::Separator();

    bool painting = m_editor->tree_paint_active();
    if (ImGui::Checkbox("Paint Mode", &painting)) m_editor->set_tree_paint_active(painting);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Hold Left Mouse in the Viewport to scatter trees under the brush");

    if (painting)
    {
        ImGui::DragFloat("Brush Radius", &m_editor->tree_brush_radius(), 0.2f, 0.5f, 500.f);
        ImGui::DragFloat("Density (per tick)", &m_editor->tree_brush_density(), 0.1f, 1.f, 200.f);
        ImGui::DragFloat("Min Size", &m_editor->tree_brush_min_size(), 0.1f, 0.1f, 200.f);
        ImGui::DragFloat("Max Size", &m_editor->tree_brush_max_size(), 0.1f, 0.1f, 200.f);
        if (m_editor->tree_brush_max_size() < m_editor->tree_brush_min_size())
            m_editor->tree_brush_max_size() = m_editor->tree_brush_min_size();

        bool randomAtlas = m_editor->tree_paint_random_atlas();
        if (ImGui::Checkbox("Random Atlas Cell", &randomAtlas)) m_editor->tree_paint_random_atlas() = randomAtlas;
        if (!randomAtlas)
        {
            int col = m_editor->tree_paint_atlas_col(), row = m_editor->tree_paint_atlas_row();
            ImGui::SetNextItemWidth(80);
            if (ImGui::DragInt("Col##treepaintcol", &col, 1.f, 0, atlasCols - 1))
                m_editor->tree_paint_atlas_col() = col;
            ImGui::SameLine();
            ImGui::SetNextItemWidth(80);
            if (ImGui::DragInt("Row##treepaintrow", &row, 1.f, 0, atlasRows - 1))
                m_editor->tree_paint_atlas_row() = row;
        }
    }
}

// Points are stored LOCAL to the node (see WayPointNode.hpp) — displayed/
// edited here in the same local space, so "Add Point" has to convert the
// 3D cursor's world position down via the node's inverse world matrix.
void InspectorPanel::DrawWayPoint(WayPointNode* wp)
{
    if (!ImGuiPropertyGrid::Section("Way Point")) return;

    bool closed = wp->closed;
    if (ImGui::Checkbox("Closed Loop", &closed)) wp->closed = closed;

    const std::vector<Vec3>& points = wp->points();
    ImGui::Text("Points: %d", (int)points.size());

    int removeIndex = -1;
    ImGui::BeginChild("##waypoints", ImVec2(0, 150), true);
    for (int i = 0; i < (int)points.size(); ++i)
    {
        ImGui::PushID(i);
        bool isSelected = m_editor->selected_waypoint() == i;
        if (ImGui::Selectable("##pick", isSelected, 0, ImVec2(14, 0))) m_editor->set_selected_waypoint(i);
        ImGui::SameLine();
        Vec3 p = points[i];
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 60.f);
        if (ImGui::DragFloat3("##pos", &p.x, 0.05f))
        {
            wp->move_point(i, p);
            m_editor->set_selected_waypoint(i);
        }
        ImGui::SameLine();
        if (ImGui::Button("X", ImVec2(24, 0))) removeIndex = i;
        ImGui::PopID();
    }
    ImGui::EndChild();

    if (removeIndex >= 0)
    {
        wp->remove_point(removeIndex);
        if (m_editor->selected_waypoint() == removeIndex) m_editor->set_selected_waypoint(-1);
    }

    if (ImGui::Button("Add Point (at 3D Cursor)", ImVec2(-FLT_MIN, 0)))
    {
        Mat4 inv = Mat4::Inverse(wp->get_world_matrix());
        Vec4 localPos = inv * Vec4(m_editor->cursor_pos(), 1.f);
        wp->add_point(Vec3(localPos.x, localPos.y, localPos.z));
        m_editor->set_selected_waypoint((int)wp->points().size() - 1);
    }
}

// Affectors (Vortex/Attractor/Turbulence/ColorOverLifetime/SizeOverLifetime)
// aren't exposed here — none of the 3 test games use anything beyond plain
// gravity/drag, which are their own base fields (see the node's own
// comment), and a generic affector-list editor is explicitly the bigger
// "Full Particle editor tied to Prefabs" item, not this pass. maxParticles
// is a construction-only param (fixed-size m_particles array) — shown
// read-only, same "delete + recreate to change" limit as Grass's blade
// type/a primitive's shape.
void InspectorPanel::DrawParticleSystem(ParticleSystemNode* ps)
{
    if (!ImGuiPropertyGrid::Section("Particle System")) return;

    ImGui::Text("Active: %d / %d", ps->active_count(), ps->max_particles());
    ImGui::SameLine();
    if (ps->getState() == EmitterState::Playing)
    {
        if (ImGui::SmallButton("Pause")) ps->pause();
    }
    else
    {
        if (ImGui::SmallButton("Play")) ps->play();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Stop")) ps->stop();

    ImGuiPropertyGrid::Begin("ps_grid");
    DrawTextureCombo(m_editor, "Texture", ps->texture);
    static const char* kBlendModes[] = {"Alpha", "Additive", "Multiply", "Screen"};
    int blend = (int)ps->blend;
    ImGuiPropertyGrid::Label("Blend");
    if (ImGui::Combo("##psblend", &blend, kBlendModes, 4)) ps->blend = (ParticleBlendMode)blend;
    ImGuiPropertyGrid::End();

    if (ImGuiPropertyGrid::Section("Emission"))
    {
        static const char* kEmissionModes[] = {"Continuous", "Burst", "One Shot", "Pulse"};
        int mode = (int)ps->emission_mode();
        float rate = ps->emission_rate();
        int burstCount = ps->burst_count();
        float burstInterval = ps->burst_interval();
        int oneShotCount = ps->one_shot_count();
        float pulseRate = ps->pulse_rate();
        int perPulse = ps->particles_per_pulse();

        ImGuiPropertyGrid::Begin("ps_emission_grid");
        ImGuiPropertyGrid::Label("Mode");
        bool modeChanged = ImGui::Combo("##psemitmode", &mode, kEmissionModes, 4);
        bool paramsChanged = false;
        switch ((EmissionMode)mode)
        {
            case EmissionMode::Continuous:
                paramsChanged |= ImGuiPropertyGrid::DragFloat("Rate (per sec)", &rate, 0.5f, 0.f, 10000.f);
                break;
            case EmissionMode::Burst:
                paramsChanged |= ImGuiPropertyGrid::DragInt("Count", &burstCount, 1.f, 0, 100000);
                paramsChanged |= ImGuiPropertyGrid::DragFloat("Interval (sec)", &burstInterval, 0.05f, 0.01f, 600.f);
                break;
            case EmissionMode::OneShot:
                paramsChanged |= ImGuiPropertyGrid::DragInt("Count", &oneShotCount, 1.f, 0, 100000);
                break;
            case EmissionMode::Pulse:
                paramsChanged |= ImGuiPropertyGrid::DragFloat("Rate (per sec)", &pulseRate, 0.05f, 0.01f, 1000.f);
                paramsChanged |= ImGuiPropertyGrid::DragInt("Per Pulse", &perPulse, 1.f, 1, 10000);
                break;
        }
        ImGuiPropertyGrid::End();

        if (modeChanged || paramsChanged)
        {
            switch ((EmissionMode)mode)
            {
                case EmissionMode::Continuous: ps->setContinuous(rate); break;
                case EmissionMode::Burst: ps->setBurst(burstCount, burstInterval); break;
                case EmissionMode::OneShot: ps->setOneShot(oneShotCount); break;
                case EmissionMode::Pulse: ps->setPulse(pulseRate, perPulse); break;
            }
        }
    }

    if (ImGuiPropertyGrid::Section("Shape"))
    {
        static const char* kShapes[] = {"Point", "Sphere", "Box", "Cone", "Circle", "Ring"};
        int shape = (int)ps->emitter_shape();
        float radius = ps->shape_radius();
        float innerRadius = ps->shape_inner_radius();
        float coneAngle = ps->shape_cone_angle_deg();
        Vec3 boxSize = ps->shape_box_size();

        ImGuiPropertyGrid::Begin("ps_shape_grid");
        ImGuiPropertyGrid::Label("Shape");
        bool shapeChanged = ImGui::Combo("##psshape", &shape, kShapes, 6);
        bool shapeParamsChanged = false;
        switch ((EmitterShape)shape)
        {
            case EmitterShape::Sphere:
                shapeParamsChanged |= ImGuiPropertyGrid::DragFloat("Radius", &radius, 0.05f, 0.f, 1000.f);
                break;
            case EmitterShape::Box:
                ImGuiPropertyGrid::Label("Size");
                shapeParamsChanged |= ImGui::DragFloat3("##psboxsize", &boxSize.x, 0.05f, 0.f, 1000.f);
                break;
            case EmitterShape::Cone:
                shapeParamsChanged |= ImGuiPropertyGrid::DragFloat("Angle (deg)", &coneAngle, 0.5f, 0.f, 179.f);
                shapeParamsChanged |= ImGuiPropertyGrid::DragFloat("Base Radius", &radius, 0.02f, 0.f, 100.f);
                break;
            case EmitterShape::Circle:
                shapeParamsChanged |= ImGuiPropertyGrid::DragFloat("Radius", &radius, 0.05f, 0.f, 1000.f);
                break;
            case EmitterShape::Ring:
                shapeParamsChanged |= ImGuiPropertyGrid::DragFloat("Outer Radius", &radius, 0.05f, 0.f, 1000.f);
                shapeParamsChanged |= ImGuiPropertyGrid::DragFloat("Inner Radius", &innerRadius, 0.05f, 0.f, 1000.f);
                break;
            default: break; // Point has no params
        }

        Vec3 offset = ps->emission_offset();
        ImGuiPropertyGrid::Label("Offset");
        bool offsetChanged = ImGui::DragFloat3("##psoffset", &offset.x, 0.02f);

        Vec3 dir = ps->emission_direction();
        ImGuiPropertyGrid::Label("Direction");
        bool dirChanged = ImGui::DragFloat3("##psdir", &dir.x, 0.01f, -1.f, 1.f);

        float spread = ps->spread_angle_deg();
        bool spreadChanged = ImGuiPropertyGrid::DragFloat("Spread (deg)", &spread, 0.5f, 0.f, 180.f);
        ImGuiPropertyGrid::End();

        if (shapeChanged || shapeParamsChanged)
        {
            switch ((EmitterShape)shape)
            {
                case EmitterShape::Point: ps->setShapePoint(); break;
                case EmitterShape::Sphere: ps->setShapeSphere(radius); break;
                case EmitterShape::Box: ps->setShapeBox(boxSize); break;
                case EmitterShape::Cone: ps->setShapeCone(coneAngle, radius); break;
                case EmitterShape::Circle: ps->setShapeCircle(radius); break;
                case EmitterShape::Ring: ps->setShapeRing(radius, innerRadius); break;
            }
        }
        if (offsetChanged) ps->setEmissionOffset(offset);
        if (dirChanged) ps->setEmissionDirection(dir);
        if (spreadChanged) ps->setSpreadAngle(spread);
    }

    if (ImGuiPropertyGrid::Section("Particle"))
    {
        ImGuiPropertyGrid::Begin("ps_particle_grid");

        float lifeMin = ps->lifetime_min(), lifeMax = ps->lifetime_max();
        bool lifeChanged = ImGuiPropertyGrid::DragFloat("Lifetime Min", &lifeMin, 0.02f, 0.01f, 600.f);
        lifeChanged |= ImGuiPropertyGrid::DragFloat("Lifetime Max", &lifeMax, 0.02f, 0.01f, 600.f);
        if (lifeChanged) ps->setLifetime(lifeMin, std::max(lifeMin, lifeMax));

        float speedMin = ps->speed_min(), speedMax = ps->speed_max();
        bool speedChanged = ImGuiPropertyGrid::DragFloat("Speed Min", &speedMin, 0.05f, 0.f, 1000.f);
        speedChanged |= ImGuiPropertyGrid::DragFloat("Speed Max", &speedMax, 0.05f, 0.f, 1000.f);
        if (speedChanged) ps->setSpeed(speedMin, std::max(speedMin, speedMax));

        Vec2 sizeStart = ps->size_start(), sizeEnd = ps->size_end();
        ImGuiPropertyGrid::Label("Size Start");
        bool sizeChanged = ImGui::DragFloat2("##pssizestart", &sizeStart.x, 0.01f, 0.f, 1000.f);
        ImGuiPropertyGrid::Label("Size End");
        sizeChanged |= ImGui::DragFloat2("##pssizeend", &sizeEnd.x, 0.01f, 0.f, 1000.f);
        if (sizeChanged) ps->setSize(sizeStart, sizeEnd);

        Vec4 colorStart = ps->color_start(), colorEnd = ps->color_end();
        ImGuiPropertyGrid::Label("Color Start");
        bool colorChanged = ImGui::ColorEdit4("##pscolorstart", &colorStart.x);
        ImGuiPropertyGrid::Label("Color End");
        colorChanged |= ImGui::ColorEdit4("##pscolorend", &colorEnd.x);
        if (colorChanged) ps->setColor(colorStart, colorEnd);

        float rotMin = ps->rot_speed_min(), rotMax = ps->rot_speed_max();
        bool rotChanged = ImGuiPropertyGrid::DragFloat("Rotation Speed Min", &rotMin, 1.f, -3600.f, 3600.f);
        rotChanged |= ImGuiPropertyGrid::DragFloat("Rotation Speed Max", &rotMax, 1.f, -3600.f, 3600.f);
        if (rotChanged) ps->setRotationSpeed(rotMin, rotMax);

        ImGuiPropertyGrid::End();
    }

    if (ImGuiPropertyGrid::Section("Physics"))
    {
        ImGuiPropertyGrid::Begin("ps_physics_grid");

        Vec3 gravity = ps->gravity();
        ImGuiPropertyGrid::Label("Gravity");
        if (ImGui::DragFloat3("##psgravity", &gravity.x, 0.1f)) ps->setGravity(gravity);

        float drag = ps->drag();
        if (ImGuiPropertyGrid::DragFloat("Drag", &drag, 0.01f, 0.f, 1.f)) ps->setDrag(drag);

        float duration = ps->duration();
        if (ImGuiPropertyGrid::DragFloat("Duration (-1 = infinite)", &duration, 0.1f, -1.f, 3600.f))
            ps->setDuration(duration);

        bool loop = ps->loop();
        if (ImGuiPropertyGrid::Checkbox("Loop", &loop)) ps->setLoop(loop);

        ImGuiPropertyGrid::End();
    }

    if (ImGuiPropertyGrid::Section("Atlas (Flipbook)", false))
    {
        // reset-on-selection-change buffers, same pattern as
        // DrawTerrainCreator's lastTerrain/heightmap statics above
        static ParticleSystemNode* lastAtlasPs = nullptr;
        static int atlasCols = 1, atlasRows = 1;
        if (ps != lastAtlasPs)
        {
            lastAtlasPs = ps;
            atlasCols = ps->use_atlas() ? ps->atlas_cols() : 1;
            atlasRows = ps->use_atlas() ? ps->atlas_rows() : 1;
        }
        ImGuiPropertyGrid::Begin("ps_atlas_grid");
        ImGuiPropertyGrid::DragInt("Columns", &atlasCols, 1.f, 1, 64);
        ImGuiPropertyGrid::DragInt("Rows", &atlasRows, 1.f, 1, 64);
        ImGuiPropertyGrid::End();
        if (ImGui::Button("Apply Grid")) ps->setAtlasGrid(atlasCols, atlasRows);
        ImGui::SameLine();
        if (!ps->use_atlas()) ImGui::BeginDisabled();
        if (ImGui::Button("Clear Atlas")) ps->clearAtlas();
        if (!ps->use_atlas()) ImGui::EndDisabled();
    }
}

// MD2/MD3 carry no clip metadata of their own (Quake's convention is an
// external .cfg this engine doesn't parse — see MorphClip's own doc
// comment) — clips are entirely hand-authored here, frame ranges read off
// frame_count() by eye/trial. No scrub bar yet: MorphAnimator has no
// seek/set_time, only play() (crossfade into a clip) — Phase 1 scope is
// "get a character on screen and playable," not a full timeline (see
// CLAUDE.md's animation panel phasing).
void InspectorPanel::DrawMorphAnimation(MorphMeshInstance* morph)
{
    if (!ImGuiPropertyGrid::Section("Morph Animation")) return;

    ImGui::Text("Frames: %d   Current: %s", morph->frame_count(),
               morph->current_clip().empty() ? "(none)" : morph->current_clip().c_str());

    std::string removeClip;
    ImGui::BeginChild("##morphclips", ImVec2(0, 120), true);
    for (const auto& kv : morph->clips())
    {
        const MorphClip& c = kv.second;
        ImGui::PushID(c.name.c_str());
        bool isCurrent = morph->current_clip() == c.name;
        if (ImGui::SmallButton(isCurrent ? "||" : ">")) morph->play(c.name);
        ImGui::SameLine();
        ImGui::Text("%s  [%d-%d @ %.0ffps%s]", c.name.c_str(), c.first, c.last, c.fps, c.loop ? ", loop" : "");
        ImGui::SameLine();
        if (ImGui::SmallButton("X")) removeClip = c.name;
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (!removeClip.empty()) morph->remove_clip(removeClip);

    ImGui::Separator();
    static char nameBuf[64] = "clip";
    static int first = 0, last = 0;
    static float fps = 10.f;
    static bool loop = true;
    ImGui::SetNextItemWidth(110);
    ImGui::InputText("##clipname", nameBuf, sizeof(nameBuf));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70);
    ImGui::DragInt("First##clipfirst", &first, 1.f, 0, morph->frame_count() > 0 ? morph->frame_count() - 1 : 0);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70);
    ImGui::DragInt("Last##cliplast", &last, 1.f, 0, morph->frame_count() > 0 ? morph->frame_count() - 1 : 0);
    ImGui::SetNextItemWidth(90);
    ImGui::DragFloat("FPS##clipfps", &fps, 0.5f, 0.1f, 120.f);
    ImGui::SameLine();
    ImGui::Checkbox("Loop##cliploop", &loop);
    if (ImGui::Button("Add Clip", ImVec2(-FLT_MIN, 0)) && nameBuf[0] != '\0')
        morph->add_clip(nameBuf, first, last, fps, loop);
}

// Materials come from the imported file's own MATS chunk (see
// CreateAssetSkinnedMeshInstance) — a lighter-weight slot picker than
// DrawMaterial's (no Surfaces list, no Kind switcher, no undo command),
// matching the "texture picks/light fields mutate directly" precedent
// this codebase already uses for lightweight edits. Clips are read from
// the SHARED SkinnedMesh resource (SkinnedMesh::clips()), not per-
// instance — attaching a new .anim file affects every instance using
// this asset, same as everything else about a shared mesh resource.
void InspectorPanel::DrawSkinnedMesh(SkinnedMeshInstance* sk)
{
    if (!ImGuiPropertyGrid::Section("Skinned Mesh")) return;

    SkinnedMesh* mesh = sk->get_mesh();
    if (!mesh)
    {
        ImGui::TextDisabled("No mesh assigned");
        return;
    }

    ImGui::Text("Bones: %d", mesh->skeleton().bone_count());

    const std::vector<Material*>& mats = sk->get_materials();
    if (!mats.empty())
    {
        static int slot = 0;
        if (mats.size() > 1)
        {
            ImGuiPropertyGrid::Begin("skinned_material_slot_grid");
            ImGuiPropertyGrid::Label("Slot");
            if (ImGui::BeginCombo("##skmaterialslot", ("Material " + std::to_string(slot)).c_str()))
            {
                for (int i = 0; i < (int)mats.size(); ++i)
                    if (ImGui::Selectable(("Material " + std::to_string(i)).c_str(), i == slot)) slot = i;
                ImGui::EndCombo();
            }
            ImGuiPropertyGrid::End();
        }
        if (slot >= (int)mats.size()) slot = 0;
        if (Material* mat = mats[slot])
        {
            ImGuiPropertyGrid::Begin("skinned_material_grid");
            DrawTextureCombo(m_editor, "Diffuse Texture", mat->diffuse);
            ImGuiPropertyGrid::Label("Base Color");
            ImGui::ColorEdit3("##skbasecolor", &mat->base_color.x,
                             ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);
            ImGuiPropertyGrid::End();
        }
    }

    ImGui::Separator();

    AnimationLayer& primary = sk->animation().layer(0);
    ImGui::Text("Current: %s", primary.current().empty() ? "(none)" : primary.current().c_str());
    ImGui::BeginChild("##skclips", ImVec2(0, 120), true);
    for (AnimationClip* c : mesh->clips())
    {
        if (!c) continue;
        ImGui::PushID(c->name().c_str());
        bool isCurrent = primary.current() == c->name();
        if (ImGui::SmallButton(isCurrent ? "||" : ">")) sk->animation().play(c->name());
        ImGui::SameLine();
        ImGui::Text("%s  [%.2fs]", c->name().c_str(), c->duration());
        ImGui::PopID();
    }
    ImGui::EndChild();

    ImGui::Separator();

    // Attach Animation: merges a .anim file's clips into this SHARED mesh
    // asset (AssetManager::loadAnimation) and remembers the association
    // (AssetEntry::targetMeshAsset) so AssetImporter::LoadProjectAssets()
    // reapplies it automatically the next time the project opens — see
    // that function's own "second pass" comment.
    static SkinnedMeshInstance* lastSk = nullptr;
    static std::string animAsset;
    if (sk != lastSk)
    {
        lastSk = sk;
        animAsset.clear();
    }

    Project* project = m_editor->project();
    ImGuiPropertyGrid::Begin("skinned_attach_grid");
    ImGuiPropertyGrid::Label("Animation File");
    std::string current = animAsset.empty() ? "None" : animAsset;
    if (ImGui::BeginCombo("##skanimfile", current.c_str()))
    {
        if (project)
            for (const AssetEntry& e : project->assets())
            {
                if (!IsAnimationFile(e.relativePath)) continue;
                if (ImGui::Selectable(e.name.c_str(), animAsset == e.name)) animAsset = e.name;
            }
        ImGui::EndCombo();
    }
    ImGuiPropertyGrid::End();

    bool canAttach = project && !animAsset.empty() && !sk->get_asset_name().empty();
    if (!canAttach) ImGui::BeginDisabled();
    if (ImGui::Button("Attach Animation", ImVec2(-FLT_MIN, 0)))
    {
        std::string animPath;
        for (AssetEntry& e : project->assets())
            if (e.name == animAsset)
            {
                e.targetMeshAsset = sk->get_asset_name();
                animPath = project->asset_path(e);
                break;
            }
        if (!animPath.empty())
            assets::AssetManager::instance().loadAnimation(sk->get_asset_name().c_str(), animPath.c_str());
        project->Save();
    }
    if (!canAttach) ImGui::EndDisabled();
    if (!canAttach && ImGui::IsItemHovered())
        ImGui::SetTooltip("Pick a .anim asset first (import one via the Assets panel)");
}

void InspectorPanel::DrawMirror(MirrorNode* mirror)
{
    if (!ImGuiPropertyGrid::Section("Mirror")) return;

    ImGuiPropertyGrid::Begin("mirror_grid");

    float size = mirror->get_size();
    if (ImGuiPropertyGrid::DragFloat("Size (half-extent)", &size, 0.5f, 1.f, 10000.f)) mirror->set_size(size);

    Vec3 tint = mirror->tint;
    ImGuiPropertyGrid::Label("Tint");
    if (ImGui::ColorEdit3("##mirrortint", &tint.x,
                          ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel))
        mirror->tint = tint;
    ImGuiPropertyGrid::DragFloat("Reflectivity", &mirror->reflectivity, 0.01f, 0.f, 1.f);

    ImGuiPropertyGrid::End();
}

void InspectorPanel::DrawLensFlare(LensFlareNode* flare)
{
    if (!ImGuiPropertyGrid::Section("Lens Flare")) return;

    ImGuiPropertyGrid::Begin("lensflare_grid");

    bool enabled = flare->is_enabled();
    if (ImGuiPropertyGrid::Checkbox("Enabled", &enabled)) flare->set_enabled(enabled);

    Vec3 sunColor = flare->get_sun_color();
    ImGuiPropertyGrid::Label("Sun Color");
    if (ImGui::ColorEdit3("##sunfcolor", &sunColor.x,
                          ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel))
        flare->set_sun_color(sunColor);

    ImGuiPropertyGrid::End();

    // per-flare-element editing (position/size/color along the sun->center
    // axis) isn't exposed yet — init_default_flares()'s built-in set is
    // what every flare gets for v1, matching the "simple" scope this was
    // asked for; a real per-element list editor is a separate follow-up
}

// Only truly authored parameters are exposed — fields a Behavior mutates
// every frame while running (yaw/pitch state, m_t, m_grounded, m_vSpeed,
// ...) are deliberately left out: editing them here would look like it
// does something persistent when the next _update() call just overwrites
// it. Each behavior's own header comment/field list was checked directly
// to draw this line, not guessed.
void InspectorPanel::DrawOneBehavior(Behavior* behavior)
{
    ImGui::PushID(behavior);
    // Section() is a plain CollapsingHeader (see ImGuiPropertyGrid.h) — safe
    // to call once per behavior even when DrawBehaviors() lists several
    // under its own "Behaviors" header; without a per-item label here,
    // multiple attached behaviors read as one ambiguous merged field list.
    if (!ImGuiPropertyGrid::Section(behavior->get_name().c_str())) { ImGui::PopID(); return; }
    ImGuiPropertyGrid::Begin("behavior_grid");
    bool enabled = behavior->enabled;
    if (ImGuiPropertyGrid::Checkbox("Enabled", &enabled)) behavior->enabled = enabled;

    if (FreeFlyBehavior* b = behavior->as<FreeFlyBehavior>())
    {
        float v;
        v = b->get_move_speed();
        if (ImGuiPropertyGrid::DragFloat("Move Speed", &v, 0.1f, 0.f, 1000.f)) b->set_move_speed(v);
        v = b->get_sprint_multiplier();
        if (ImGuiPropertyGrid::DragFloat("Sprint Mult.", &v, 0.05f, 0.f, 50.f)) b->set_sprint_multiplier(v);
        v = b->get_mouse_sensitivity();
        if (ImGuiPropertyGrid::DragFloat("Mouse Sens.", &v, 0.01f, 0.001f, 5.f)) b->set_mouse_sensitivity(v);
    }
    else if (OrbitBehavior* b = behavior->as<OrbitBehavior>())
    {
        Vec3 pivot = b->get_pivot();
        ImGuiPropertyGrid::Label("Pivot");
        if (ImGui::DragFloat3("##pivot", &pivot.x, 0.1f)) b->set_pivot(pivot);
        float v = b->get_distance();
        if (ImGuiPropertyGrid::DragFloat("Distance", &v, 0.1f, 0.01f, 10000.f)) b->set_distance(v);
        v = b->get_sensitivity();
        if (ImGuiPropertyGrid::DragFloat("Sensitivity", &v, 0.01f, 0.001f, 5.f)) b->set_sensitivity(v);
        v = b->get_zoom_speed();
        if (ImGuiPropertyGrid::DragFloat("Zoom Speed", &v, 0.05f, 0.01f, 50.f)) b->set_zoom_speed(v);
        float mn = b->get_min_distance(), mx = b->get_max_distance();
        bool changed = ImGuiPropertyGrid::DragFloat("Min Dist", &mn, 0.1f, 0.01f, mx);
        changed |= ImGuiPropertyGrid::DragFloat("Max Dist", &mx, 0.1f, mn, 100000.f);
        if (changed) b->set_distance_limits(mn, mx);
    }
    else if (FollowBehavior* b = behavior->as<FollowBehavior>())
    {
        Vec3 offset = b->get_offset();
        ImGuiPropertyGrid::Label("Offset");
        if (ImGui::DragFloat3("##offset", &offset.x, 0.1f)) b->set_offset(offset);
        float v = b->get_smooth();
        if (ImGuiPropertyGrid::DragFloat("Smoothing", &v, 0.1f, 0.f, 100.f)) b->set_smooth(v);
        bool lookAt = b->get_look_at();
        if (ImGuiPropertyGrid::Checkbox("Look At Target", &lookAt)) b->set_look_at(lookAt);
    }
    else if (OscillateBehavior* b = behavior->as<OscillateBehavior>())
    {
        Vec3 axis = b->get_axis();
        ImGuiPropertyGrid::Label("Axis");
        if (ImGui::DragFloat3("##axis", &axis.x, 0.01f)) b->set_axis(axis);
        float v = b->get_amplitude();
        if (ImGuiPropertyGrid::DragFloat("Amplitude", &v, 0.05f, 0.f, 1000.f)) b->set_amplitude(v);
        v = b->get_frequency();
        if (ImGuiPropertyGrid::DragFloat("Frequency", &v, 0.01f, 0.f, 100.f)) b->set_frequency(v);
    }
    else if (RotatorBehavior* b = behavior->as<RotatorBehavior>())
    {
        Vec3 axis = b->get_axis();
        ImGuiPropertyGrid::Label("Axis");
        if (ImGui::DragFloat3("##axis", &axis.x, 0.01f)) b->set_axis(axis);
        float v = b->get_speed();
        if (ImGuiPropertyGrid::DragFloat("Speed (deg/s)", &v, 0.5f, -3600.f, 3600.f)) b->set_speed(v);
    }
    else if (MayaBehavior* b = behavior->as<MayaBehavior>())
    {
        Vec3 target = b->get_target_point();
        ImGuiPropertyGrid::Label("Target");
        if (ImGui::DragFloat3("##target", &target.x, 0.1f)) b->set_target_point(target);
        float v = b->get_distance();
        if (ImGuiPropertyGrid::DragFloat("Distance", &v, 0.1f, 0.01f, 100000.f)) b->set_distance(v);
        float mn = b->get_min_distance(), mx = b->get_max_distance();
        bool changed = ImGuiPropertyGrid::DragFloat("Min Dist", &mn, 0.1f, 0.01f, mx);
        changed |= ImGuiPropertyGrid::DragFloat("Max Dist", &mx, 0.1f, mn, 100000.f);
        if (changed) b->set_distance_limits(mn, mx);
        v = b->get_orbit_speed();
        if (ImGuiPropertyGrid::DragFloat("Orbit Speed", &v, 0.01f, 0.f, 50.f)) b->set_orbit_speed(v);
        v = b->get_pan_speed();
        if (ImGuiPropertyGrid::DragFloat("Pan Speed", &v, 0.01f, 0.f, 50.f)) b->set_pan_speed(v);
        v = b->get_zoom_speed();
        if (ImGuiPropertyGrid::DragFloat("Zoom Speed", &v, 0.05f, 0.01f, 50.f)) b->set_zoom_speed(v);
    }
    else if (CharacterBehavior* b = behavior->as<CharacterBehavior>())
    {
        Vec3 radius = b->get_radius();
        ImGuiPropertyGrid::Label("Radius (x/y/z)");
        if (ImGui::DragFloat3("##radius", &radius.x, 0.01f, 0.01f, 100.f)) b->set_radius(radius);
        float v = b->get_eye_offset();
        if (ImGuiPropertyGrid::DragFloat("Eye Offset", &v, 0.05f, 0.f, 10.f)) b->set_eye_offset(v);
        v = b->get_ground_y();
        if (ImGuiPropertyGrid::DragFloat("Ground Y", &v, 0.1f, -10000.f, 10000.f)) b->set_ground_y(v);
        v = b->get_third_person();
        if (ImGuiPropertyGrid::DragFloat("Camera Boom", &v, 0.1f, 0.f, 100.f)) b->set_third_person(v);
        v = b->get_turn_speed();
        if (ImGuiPropertyGrid::DragFloat("Turn Speed", &v, 1.f, 0.f, 3600.f)) b->set_turn_speed(v);
        v = b->get_mouse_sensitivity();
        if (ImGuiPropertyGrid::DragFloat("Mouse Sens.", &v, 0.01f, 0.001f, 5.f)) b->set_mouse_sensitivity(v);
        float fwd = b->get_forward_speed(), back = b->get_backward_speed();
        bool changed = ImGuiPropertyGrid::DragFloat("Forward Speed", &fwd, 0.1f, 0.f, 1000.f);
        changed |= ImGuiPropertyGrid::DragFloat("Backward Speed", &back, 0.1f, 0.f, 1000.f);
        if (changed) b->set_speeds(fwd, back);
        v = b->get_sprint_multiplier();
        if (ImGuiPropertyGrid::DragFloat("Sprint Mult.", &v, 0.05f, 0.f, 50.f)) b->set_sprint_multiplier(v);
        v = b->get_gravity();
        if (ImGuiPropertyGrid::DragFloat("Gravity", &v, 0.5f, 0.f, 1000.f)) b->set_gravity(v);
        v = b->get_jump_speed();
        if (ImGuiPropertyGrid::DragFloat("Jump Speed", &v, 0.1f, 0.f, 1000.f)) b->set_jump_speed(v);
        v = b->get_ground_snap();
        if (ImGuiPropertyGrid::DragFloat("Ground Snap", &v, 0.05f, 0.f, 100.f)) b->set_ground_snap(v);
        bool mouseLook = b->get_mouse_look();
        if (ImGuiPropertyGrid::Checkbox("Mouse Look", &mouseLook)) b->set_mouse_look(mouseLook);
    }
    ImGuiPropertyGrid::End();
    ImGui::PopID();
}

// Attaching is add_child(new XBehavior()) directly (Behavior.hpp's own doc
// comment: "add_child(new FreeFlyBehavior())") — plain mutation, no
// CommandStack entry, same "selection/lightweight edits aren't undoable"
// tier as everything else in this file. Removing one isn't offered here —
// it already shows up as a normal child node in the Hierarchy panel, whose
// existing (undoable) Delete already covers it; no reason for a second,
// non-undoable delete path here too.
void InspectorPanel::DrawBehaviors(Node3D* node)
{
    if (!ImGuiPropertyGrid::Section("Behaviors")) return;

    for (Node* child : node->get_children())
        if (Behavior* b = child->as<Behavior>())
            DrawOneBehavior(b);

    // FreeFly/Orbit/Maya/Character all write position + look_at (or
    // eye/mouse-look) straight onto the target (see each one's own header
    // comment) — only meaningful when the target IS the camera; offering
    // them on a mesh/light/etc. just silently does nothing useful.
    // Rotator/Oscillate are generic transform animators (any Node3D);
    // Follow explicitly covers both a chase CAM and a plain companion
    // prop by its own doc, so it stays available either way.
    struct Entry
    {
        const char* label;
        int kind;
    };
    static const Entry kAllEntries[] = {
        {"Free Fly", 0}, {"Orbit", 1}, {"Follow", 2}, {"Oscillate", 3},
        {"Rotator", 4},  {"Maya", 5},  {"Character", 6},
    };
    static const Entry kNonCameraEntries[] = {
        {"Follow", 2},
        {"Oscillate", 3},
        {"Rotator", 4},
    };

    bool isCamera = node->as<Camera3D>() != nullptr;
    const Entry* entries = isCamera ? kAllEntries : kNonCameraEntries;
    int count = isCamera ? (int)(sizeof(kAllEntries) / sizeof(kAllEntries[0]))
                         : (int)(sizeof(kNonCameraEntries) / sizeof(kNonCameraEntries[0]));

    static int addIndex = 0;
    if (addIndex >= count) addIndex = 0;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
    if (ImGui::BeginCombo("##addbehavior", entries[addIndex].label))
    {
        for (int i = 0; i < count; ++i)
            if (ImGui::Selectable(entries[i].label, addIndex == i)) addIndex = i;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Add Behavior"))
    {
        switch (entries[addIndex].kind)
        {
            case 0: node->add_child(new FreeFlyBehavior()); break;
            case 1: node->add_child(new OrbitBehavior()); break;
            case 2: node->add_child(new FollowBehavior()); break;
            case 3: node->add_child(new OscillateBehavior()); break;
            case 4: node->add_child(new RotatorBehavior()); break;
            case 5: node->add_child(new MayaBehavior()); break;
            case 6: node->add_child(new CharacterBehavior()); break;
        }
    }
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

    if (LensFlareNode* flare = selNode->as<LensFlareNode>())
        DrawLensFlare(flare);

    if (BillboardNode* bb = selNode->as<BillboardNode>())
        DrawBillboard(bb);

    if (WaterNode* water = selNode->as<WaterNode>()) // matches OceanNode too (is-a WaterNode)
        DrawWater(water);

    if (MirrorNode* mirror = selNode->as<MirrorNode>())
        DrawMirror(mirror);

    if (GrassSystemNode* grass = selNode->as<GrassSystemNode>())
    {
        DrawGrassSystem(grass);
        // a blade-type change deletes `grass` and selects a replacement
        // node in place (see DrawGrassSystem) — selNode is dangling past
        // that point, so bail out before any of the as<>() checks below
        // touch it again
        if (m_editor->selected() != selNode)
        {
            ImGui::End();
            return;
        }
    }

    if (WayPointNode* wp = selNode->as<WayPointNode>())
        DrawWayPoint(wp);

    if (ParticleSystemNode* ps = selNode->as<ParticleSystemNode>())
        DrawParticleSystem(ps);

    if (TreeSystemNode* trees = selNode->as<TreeSystemNode>())
        DrawTreeSystem(trees);

    if (TerrainLodNode* lod = selNode->as<TerrainLodNode>())
        DrawTerrainLod(lod);

    if (InfiniteTerrainNode* inf = selNode->as<InfiniteTerrainNode>())
        DrawInfiniteTerrain(inf);

    if (TiledTerrainNode* tiled = selNode->as<TiledTerrainNode>())
    {
        DrawTiledTerrain(tiled);
        // the blank-state Create button deletes `tiled` and selects a
        // replacement node in place (same shape as DrawGrassSystem's
        // blade-type switch) — selNode is dangling past that point, so
        // bail out before any of the as<>() checks below touch it again
        if (m_editor->selected() != selNode)
        {
            ImGui::End();
            return;
        }
    }

    if (TerrainPagingNode* paging = selNode->as<TerrainPagingNode>())
        DrawTerrainPaging(paging);

    if (SkinnedMeshInstance* sk = selNode->as<SkinnedMeshInstance>())
        DrawSkinnedMesh(sk);

    if (MeshInstance* mesh = selNode->as<MeshInstance>())
    {
        DrawMesh(mesh);
        DrawMaterial(mesh);
        DrawLightmapBaker(mesh);
        DrawMeshFlags(mesh);
        // see the dynamic_cast comment on SceneSerializer::SaveNode's
        // identical check — MorphMeshInstance has no own NodeType on
        // purpose, so as<T>() can't distinguish it from a plain MeshInstance
        if (MorphMeshInstance* morph = dynamic_cast<MorphMeshInstance*>(mesh)) DrawMorphAnimation(morph);
    }

    // Behavior nodes are themselves plain Node (not Node3D — see
    // Behavior.hpp, they write another node's transform, they don't have
    // their own), so DrawBehaviors() below (which lists a Node3D's
    // attached Behavior children) never reaches a Behavior selected
    // DIRECTLY in the Hierarchy — it's a normal row there like any other
    // child node, and clicking it is a completely natural thing to do.
    // Without this, selecting one showed nothing but name/tag/visible/
    // active in the Inspector; every actual field was reachable only via
    // its parent's Behaviors section.
    if (Behavior* behaviorDirect = selNode->as<Behavior>())
        DrawOneBehavior(behaviorDirect);

    if (Node3D* behaviorHost = selNode->as<Node3D>())
        DrawBehaviors(behaviorHost);

    ImGui::End();
}
