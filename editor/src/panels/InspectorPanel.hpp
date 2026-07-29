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
    void DrawPrimitiveCreator(class MeshInstance* mesh);
    void DrawTerrainCreator(class TerrainNode* terrain);
    void DrawTerrainLod(class TerrainLodNode* lod);
    void DrawInfiniteTerrain(class InfiniteTerrainNode* inf);
    void DrawTiledTerrain(class TiledTerrainNode* tiled);
    void DrawTerrainPaging(class TerrainPagingNode* paging);
    void DrawSkinnedMesh(class SkinnedMeshInstance* sk);
    void DrawParticleSystem(class ParticleSystemNode* ps);
    void DrawTreeSystem(class TreeSystemNode* trees);
    void DrawMesh(class MeshInstance* mesh);
    void DrawMaterial(class MeshInstance* mesh);
    void DrawLightmapBaker(class MeshInstance* mesh); // only shown once mesh->get_mesh()->has_lightmap_uvs()
    void DrawMeshFlags(class MeshInstance* mesh);
    void DrawCamera(class Camera3D* camera);
    void DrawLight(class LightNode* light);
    void DrawLensFlare(class LensFlareNode* flare);
    void DrawBillboard(class BillboardNode* bb);
    void DrawWater(class WaterNode* water); // also handles OceanNode (is-a WaterNode)
    void DrawMirror(class MirrorNode* mirror);
    void DrawGrassSystem(class GrassSystemNode* grass);
    void DrawWayPoint(class WayPointNode* wp);
    void DrawMorphAnimation(class MorphMeshInstance* morph);
    void DrawBehaviors(class Node3D* node); // lists attached Behavior children + "Add Behavior"
    void DrawOneBehavior(class Behavior* behavior); // dispatches to the concrete type's own fields
};
