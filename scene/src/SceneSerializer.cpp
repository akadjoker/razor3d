#include "scene/SceneSerializer.hpp"
#include <json.hpp>
#include <fstream>
#include <scene/Scene.hpp>
#include <scene/Node3D.hpp>
#include <scene/MeshInstance.hpp>
#include <scene/Material.hpp>
#include <scene/AssetManager.hpp>
#include <scene/Camera3D.hpp>
#include <scene/LightNode.hpp>
#include <scene/ReflectiveMaterial.hpp>
#include <scene/PBRMaterial.hpp>
#include <scene/Pixmap.hpp>
#include <scene/LensFlareNode.hpp>
#include <scene/BillboardNode.hpp>
#include <scene/WaterNode.hpp>
#include <scene/OceanNode.hpp>
#include <scene/MirrorNode.hpp>
#include <scene/GrassSystemNode.hpp>
#include <scene/TreeSystemNode.hpp>
#include <scene/WayPointNode.hpp>
#include <scene/MorphMeshInstance.hpp>
#include <scene/SkinnedMeshInstance.hpp>
#include <scene/SkinnedMesh.hpp>
#include <scene/MorphAnimation.hpp>
#include <scene/TerrainNode.hpp>
#include <scene/TerrainLodNode.hpp>
#include <scene/InfiniteTerrainNode.hpp>
#include <scene/TiledTerrainNode.hpp>
#include <scene/TerrainPagingNode.hpp>
#include <scene/ParticleSystemNode.hpp>
#include <scene/FreeFlyBehavior.hpp>
#include <scene/OrbitBehavior.hpp>
#include <scene/FollowBehavior.hpp>
#include <scene/OscillateBehavior.hpp>
#include <scene/RotatorBehavior.hpp>
#include <scene/MayaBehavior.hpp>
#include <scene/CharacterBehavior.hpp>
#include <coregl/gl_log.hpp>

using json = nlohmann::json;

namespace
{
int g_nextAssetId = 0;

std::string UniqueAssetName(const std::string& base)
{
    return "editor_" + base + "_" + std::to_string(g_nextAssetId++);
}

Mesh* BuildPrimitiveMesh(PrimitiveType type, const std::string& assetName, const PrimitiveDims& dims)
{
    assets::AssetManager& assets = assets::AssetManager::instance();
    switch (type)
    {
        case PrimitiveType::Cube: return assets.createCube(assetName.c_str(), dims.x, dims.y, dims.z);
        case PrimitiveType::Sphere:
            return assets.createSphere(assetName.c_str(), dims.x, dims.segments_a, dims.segments_b);
        case PrimitiveType::Plane:
            return assets.createPlane(assetName.c_str(), dims.x, dims.y, dims.uv_tiles, dims.segments_a,
                                      dims.segments_b);
        case PrimitiveType::Cylinder:
            return assets.createCylinder(assetName.c_str(), dims.x, dims.y, dims.segments_b);
        case PrimitiveType::Cone: return assets.createCone(assetName.c_str(), dims.x, dims.y, dims.segments_b);
        case PrimitiveType::Capsule:
            return assets.createCapsule(assetName.c_str(), dims.x, dims.y, dims.segments_a, dims.segments_b);
        case PrimitiveType::Torus:
            return assets.createTorus(assetName.c_str(), dims.x, dims.y, dims.segments_a, dims.segments_b);
        case PrimitiveType::Heightfield:
        {
            if (dims.heightmap.empty())
            {
                gl::Log::Error("Heightfield: no heightmap image set");
                return nullptr;
            }
            scene::Pixmap pix;
            if (!pix.load(dims.heightmap.c_str()) || !pix.is_valid())
            {
                gl::Log::Error("Heightfield: failed to load heightmap '%s'", dims.heightmap.c_str());
                return nullptr;
            }
            // luminance per pixel, scaled into world-unit heights —
            // createHeightfield takes real heights, not raw 0..1 pixel data
            std::vector<float> heights((size_t)pix.width * (size_t)pix.height);
            for (int y = 0; y < pix.height; ++y)
                for (int x = 0; x < pix.width; ++x)
                {
                    scene::Color c = pix.get_pixel_color((gl::u32)x, (gl::u32)y);
                    float lum = c.red() * 0.299f + c.green() * 0.587f + c.blue() * 0.114f;
                    heights[(size_t)y * pix.width + x] = lum * dims.height_scale;
                }
            return assets.createHeightfield(assetName.c_str(), heights.data(), pix.width, pix.height, dims.x,
                                            dims.uv_tiles);
        }
    }
    return nullptr;
}

void SaveNode(Node* node, json& out, Camera3D* activeCamera); // mutually recursive with SaveBehaviorNode below

// Behavior isn't a Node3D (no transform of its own — it writes its target's
// instead, see Behavior.hpp), so it can't go through the rest of SaveNode
// below, which assumes one. Handled as its own self-contained branch,
// including its own tag/visible/active/children tail (small duplication of
// SaveNode's own tail, but cheaper than threading an "am I a Node3D" flag
// through that whole function for one node type).
void SaveBehaviorNode(Node* node, json& out)
{
    Behavior* b = static_cast<Behavior*>(node);
    out["name"] = node->get_name();
    out["type"] = "behavior";
    out["enabled"] = b->enabled;

    if (FreeFlyBehavior* ff = b->as<FreeFlyBehavior>())
    {
        out["behavior_kind"] = "free_fly";
        out["move_speed"] = ff->get_move_speed();
        out["sprint"] = ff->get_sprint_multiplier();
        out["sensitivity"] = ff->get_mouse_sensitivity();
    }
    else if (OrbitBehavior* ob = b->as<OrbitBehavior>())
    {
        out["behavior_kind"] = "orbit";
        Vec3 pivot = ob->get_pivot();
        out["pivot"] = {pivot.x, pivot.y, pivot.z};
        out["distance"] = ob->get_distance();
        out["sensitivity"] = ob->get_sensitivity();
        out["zoom_speed"] = ob->get_zoom_speed();
        out["min_dist"] = ob->get_min_distance();
        out["max_dist"] = ob->get_max_distance();
    }
    else if (FollowBehavior* fb = b->as<FollowBehavior>())
    {
        out["behavior_kind"] = "follow";
        Vec3 offset = fb->get_offset();
        out["offset"] = {offset.x, offset.y, offset.z};
        out["smooth"] = fb->get_smooth();
        out["look_at"] = fb->get_look_at();
        // fb->m_follow (which OTHER node to chase) is intentionally not
        // saved — it's a raw Node3D* set at runtime by game code, not
        // something the editor currently has a "pick a node" UI for
    }
    else if (OscillateBehavior* osc = b->as<OscillateBehavior>())
    {
        out["behavior_kind"] = "oscillate";
        Vec3 axis = osc->get_axis();
        out["axis"] = {axis.x, axis.y, axis.z};
        out["amplitude"] = osc->get_amplitude();
        out["frequency"] = osc->get_frequency();
    }
    else if (RotatorBehavior* rot = b->as<RotatorBehavior>())
    {
        out["behavior_kind"] = "rotator";
        Vec3 axis = rot->get_axis();
        out["axis"] = {axis.x, axis.y, axis.z};
        out["speed"] = rot->get_speed();
    }
    else if (MayaBehavior* maya = b->as<MayaBehavior>())
    {
        out["behavior_kind"] = "maya";
        Vec3 target = maya->get_target_point();
        out["target"] = {target.x, target.y, target.z};
        out["distance"] = maya->get_distance();
        out["min_dist"] = maya->get_min_distance();
        out["max_dist"] = maya->get_max_distance();
        out["orbit_speed"] = maya->get_orbit_speed();
        out["pan_speed"] = maya->get_pan_speed();
        out["zoom_speed"] = maya->get_zoom_speed();
    }
    else if (CharacterBehavior* ch = b->as<CharacterBehavior>())
    {
        out["behavior_kind"] = "character";
        Vec3 radius = ch->get_radius();
        out["radius"] = {radius.x, radius.y, radius.z};
        out["eye_offset"] = ch->get_eye_offset();
        out["ground_y"] = ch->get_ground_y();
        out["boom"] = ch->get_third_person();
        out["turn_speed"] = ch->get_turn_speed();
        out["sensitivity"] = ch->get_mouse_sensitivity();
        out["forward_speed"] = ch->get_forward_speed();
        out["backward_speed"] = ch->get_backward_speed();
        out["sprint"] = ch->get_sprint_multiplier();
        out["gravity"] = ch->get_gravity();
        out["jump_speed"] = ch->get_jump_speed();
        out["ground_snap"] = ch->get_ground_snap();
        out["mouse_look"] = ch->get_mouse_look();
    }

    if (!node->tag.empty()) out["tag"] = node->tag;
    if (!node->visible) out["visible"] = false;
    if (!node->active) out["active"] = false;

    out["children"] = json::array();
    for (Node* child : node->get_children())
    {
        json childJson;
        SaveNode(child, childJson, nullptr);
        if (!childJson.empty()) out["children"].push_back(childJson);
    }
}

// Shared by the primitive-mesh and terrain save branches below — both
// carry a single Material the same way (a MeshInstance's materials()[0]).
void SaveMaterialFields(json& materialOut, Material* mat)
{
    materialOut["color"] = {mat->base_color.x, mat->base_color.y, mat->base_color.z};
    materialOut["double_sided"] = mat->double_sided;
    materialOut["unlit"] = mat->unlit;
    if (mat->kind == MaterialKind::Reflective)
    {
        materialOut["kind"] = "reflective";
        materialOut["reflectivity"] = static_cast<ReflectiveMaterial*>(mat)->reflectivity;
    }
    else if (mat->kind == MaterialKind::PBR)
    {
        PBRMaterial* pbr = static_cast<PBRMaterial*>(mat);
        materialOut["kind"] = "pbr";
        materialOut["metallic"] = pbr->metallic;
        materialOut["roughness"] = pbr->roughness;
    }
}

void SaveNode(Node* node, json& out, Camera3D* activeCamera)
{
    if (node->get_type() == NT_BEHAVIOR)
    {
        SaveBehaviorNode(node, out);
        return;
    }

    Node3D* n3d = node->as<Node3D>();
    if (!n3d) return;

    out["name"] = node->get_name();

    if (node->get_type() == NT_MESHINSTANCE)
    {
        MeshInstance* mi = static_cast<MeshInstance*>(node);
        out["type"] = "mesh";
        out["cast_shadow"] = mi->cast_shadow;

        if (!mi->get_asset_name().empty())
        {
            // imported mesh: materials come from the file itself, not
            // user-edited — nothing else to save beyond which asset it is
            out["asset"] = mi->get_asset_name();

            // MorphMeshInstance deliberately has no own NodeType (see its
            // header) — as<T>() isn't safe to distinguish it from a plain
            // MeshInstance (both would match NT_MESHINSTANCE), so this is
            // the one place in this file that uses dynamic_cast instead.
            if (MorphMeshInstance* morph = dynamic_cast<MorphMeshInstance*>(mi))
            {
                json clips = json::array();
                for (const auto& kv : morph->clips())
                {
                    const MorphClip& c = kv.second;
                    clips.push_back({{"name", c.name}, {"first", c.first}, {"last", c.last}, {"fps", c.fps},
                                    {"loop", c.loop}});
                }
                out["morph_clips"] = clips;
                if (!morph->current_clip().empty()) out["morph_current_clip"] = morph->current_clip();
            }
        }
        else
        {
            out["primitive"] = mi->get_primitive_name();
            out["dims"]["x"] = mi->primitive_dims.x;
            out["dims"]["y"] = mi->primitive_dims.y;
            out["dims"]["z"] = mi->primitive_dims.z;
            out["dims"]["seg_a"] = mi->primitive_seg_a;
            out["dims"]["seg_b"] = mi->primitive_seg_b;
            out["dims"]["uv_tiles"] = mi->primitive_uv_tiles;
            if (!mi->primitive_heightmap.empty())
            {
                out["dims"]["heightmap"] = mi->primitive_heightmap;
                out["dims"]["height_scale"] = mi->primitive_height_scale;
            }
            const std::vector<Material*>& mats = mi->get_materials();
            if (!mats.empty() && mats[0]) SaveMaterialFields(out["material"], mats[0]);
        }
    }
    else if (node->get_type() == NT_TERRAIN)
    {
        TerrainNode* terrain = static_cast<TerrainNode*>(node);
        out["type"] = "terrain";
        out["cast_shadow"] = terrain->cast_shadow;
        out["heightmap"] = terrain->heightmap_path();
        Vec3 scale = terrain->get_terrain_scale();
        out["dims"]["x"] = scale.x;
        out["dims"]["y"] = scale.y;
        out["dims"]["z"] = scale.z;
        out["dims"]["tex_u"] = terrain->tex_u();
        out["dims"]["tex_v"] = terrain->tex_v();
        const std::vector<Material*>& mats = terrain->get_materials();
        if (!mats.empty() && mats[0]) SaveMaterialFields(out["material"], mats[0]);
    }
    else if (node->get_type() == NT_TERRAINLOD)
    {
        TerrainLodNode* lod = static_cast<TerrainLodNode*>(node);
        out["type"] = "terrain_lod";
        out["cast_shadow"] = lod->cast_shadow;
        out["heightmap"] = lod->heightmap_path();
        out["height_scale"] = lod->height_scale();
        out["smooth_factor"] = lod->smooth_factor();
        out["texture_scale"] = lod->texture_scale();
        out["max_lod"] = lod->max_lod();
        out["patch_size"] = lod->patch_size();
        const std::vector<Material*>& mats = lod->get_materials();
        if (!mats.empty() && mats[0]) SaveMaterialFields(out["material"], mats[0]);
    }
    else if (node->get_type() == NT_TILEDTERRAIN)
    {
        TiledTerrainNode* tiled = static_cast<TiledTerrainNode*>(node);
        out["type"] = "tiled_terrain";
        out["cast_shadow"] = tiled->cast_shadow;
        out["tiles_in_side"] = tiled->get_tiles_in_side();
        out["tiles_per_patch"] = tiled->get_tiles_per_patch();
        out["patch_len"] = tiled->get_patch_len();
        out["default_tile"] = tiled->get_default_tile();
        out["map_w"] = tiled->get_map_w();
        out["map_h"] = tiled->get_map_h();
        if (tiled->tile_data())
        {
            json tileArr = json::array();
            u32 mw = tiled->get_map_w(), mh = tiled->get_map_h();
            for (u32 i = 0; i < mw * mh; ++i) tileArr.push_back(tiled->tile_data()[i]);
            out["tiles"] = tileArr;
        }
        const std::vector<Material*>& mats = tiled->get_materials();
        if (!mats.empty() && mats[0]) SaveMaterialFields(out["material"], mats[0]);
    }
    else if (node->get_type() == NT_INFINITETERRAIN)
    {
        InfiniteTerrainNode* inf = static_cast<InfiniteTerrainNode*>(node);
        out["type"] = "infinite_terrain";
        out["heightmap"] = inf->heightmap_path();
        out["height_scale"] = inf->height_scale();
        out["visible_half"] = inf->visible_half();
        out["verts_per_patch"] = inf->verts_per_patch();
        out["patch_world"] = inf->patch_world();
        out["heightmap_world"] = inf->heightmap_world();
        if (Material* mat = inf->get_material()) SaveMaterialFields(out["material"], mat);
    }
    else if (node->get_type() == NT_TERRAINPAGING)
    {
        TerrainPagingNode* paging = static_cast<TerrainPagingNode*>(node);
        out["type"] = "terrain_paging";
        out["page_size"] = paging->page_size();
        out["cell_size"] = paging->cell_size();
        out["load_radius"] = paging->load_radius();
        out["hold_radius"] = paging->hold_radius();
        out["prewarm"] = paging->prewarm();
        out["max_pixel_error"] = paging->max_pixel_error();
        out["debug_colors"] = paging->debug_colors();
        out["bounded"] = paging->bounded();
        if (paging->bounded())
        {
            out["extent_min_x"] = paging->extent_min_x();
            out["extent_min_y"] = paging->extent_min_y();
            out["extent_max_x"] = paging->extent_max_x();
            out["extent_max_y"] = paging->extent_max_y();
        }
        if (!paging->heightmap_path().empty())
        {
            out["heightmap"] = paging->heightmap_path();
            out["heightmap_min"] = paging->heightmap_min_height();
            out["heightmap_max"] = paging->heightmap_max_height();
        }
        if (paging->diffuse_texture())
        {
            std::string n = assets::AssetManager::instance().nameForTexture(paging->diffuse_texture());
            if (!n.empty()) out["diffuse_texture"] = n;
        }
        if (paging->detail_texture())
        {
            std::string n = assets::AssetManager::instance().nameForTexture(paging->detail_texture());
            if (!n.empty()) out["detail_texture"] = n;
        }
        out["detail_scale"] = paging->detail_scale();
        out["fog_enabled"] = paging->fog_enabled();
        Vec3 fogColor = paging->fog_color();
        out["fog_color"] = {fogColor.x, fogColor.y, fogColor.z};
        out["fog_start"] = paging->fog_start();
        out["fog_end"] = paging->fog_end();
    }
    else if (node->get_type() == NT_CAMERA3D)
    {
        Camera3D* cam = static_cast<Camera3D*>(node);
        out["type"] = "camera";
        out["fov"] = cam->get_fov();
        out["near"] = cam->get_near();
        out["far"] = cam->get_far();
        out["orthographic"] = cam->get_projection_type() == Projection::Orthographic;
        out["ortho_size"] = cam->get_ortho_size();
        if (cam == activeCamera) out["active_camera"] = true;
    }
    else if (node->get_type() == NT_POINTLIGHT || node->get_type() == NT_SPOTLIGHT)
    {
        LightNode* light = static_cast<LightNode*>(node);
        out["type"] = node->get_type() == NT_POINTLIGHT ? "point_light" : "spot_light";
        out["color"] = {light->color.x, light->color.y, light->color.z};
        out["intensity"] = light->intensity;
        out["cast_shadows"] = light->cast_shadows;
        out["shadow_resolution"] = light->shadow_resolution;
        if (node->get_type() == NT_POINTLIGHT) out["range"] = static_cast<PointLight*>(light)->range;
        else
        {
            SpotLight* spot = static_cast<SpotLight*>(light);
            out["range"] = spot->range;
            out["inner_angle_deg"] = spot->inner_angle * (180.f / 3.14159265f);
            out["outer_angle_deg"] = spot->outer_angle * (180.f / 3.14159265f);
        }
    }
    else if (node->get_type() == NT_LENSFLARE)
    {
        LensFlareNode* flare = static_cast<LensFlareNode*>(node);
        out["type"] = "lens_flare";
        out["enabled"] = flare->is_enabled();
        Vec3 sunColor = flare->get_sun_color();
        out["sun_color"] = {sunColor.x, sunColor.y, sunColor.z};
    }
    else if (node->get_type() == NT_BILLBOARD)
    {
        BillboardNode* bb = static_cast<BillboardNode*>(node);
        out["type"] = "billboard";
        Vec2 size = bb->get_size();
        out["size"] = {size.x, size.y};
        Vec4 color = bb->get_color();
        out["color"] = {color.x, color.y, color.z, color.w};
        Vec4 uv = bb->get_uv_rect();
        out["uv_rect"] = {uv.x, uv.y, uv.z, uv.w};
        out["view_mode"] = bb->view_mode() == BillboardViewMode::Free      ? "free"
                            : bb->view_mode() == BillboardViewMode::Upright ? "upright"
                                                                             : "fixed";
        out["blend"] = bb->blend == ParticleBlendMode::Additive ? "additive"
                       : bb->blend == ParticleBlendMode::Multiply ? "multiply"
                       : bb->blend == ParticleBlendMode::Screen   ? "screen"
                                                                   : "alpha";
        out["depth_test"] = bb->depthTest;
        if (bb->texture)
        {
            std::string texName = assets::AssetManager::instance().nameForTexture(bb->texture);
            if (!texName.empty()) out["texture"] = texName;
        }
        // flip-book atlas animation (set_animated_grid) isn't exposed yet —
        // a static uv_rect/atlas cell is the whole v1 scope, matching
        // LensFlare's own "simple" scope above
    }
    else if (node->get_type() == NT_OCEAN)
    {
        OceanNode* ocean = static_cast<OceanNode*>(node);
        out["type"] = "ocean";
        out["size"] = ocean->get_size();
        out["ocean_color"] = {ocean->ocean_color.x, ocean->ocean_color.y, ocean->ocean_color.z,
                              ocean->ocean_color.w};
        out["color_blend"] = ocean->color_blend;
        out["bump_strength"] = ocean->bump_strength;
        out["bump_uv_scale"] = ocean->bump_uv_scale;
        out["wind_force"] = ocean->wind_force;
        out["wind_dir"] = {ocean->wind_dir.x, ocean->wind_dir.y};
        out["depth_scale"] = ocean->depth_scale;
        out["shore_fade"] = ocean->shore_fade;
        out["foam_range"] = ocean->foam_range;
        out["foam_scale"] = ocean->foam_scale;
        out["foam_speed"] = ocean->foam_speed;
        out["foam_intensity"] = ocean->foam_intensity;
        out["wave1"] = {ocean->wave1.x, ocean->wave1.y, ocean->wave1.z, ocean->wave1.w};
        out["wave2"] = {ocean->wave2.x, ocean->wave2.y, ocean->wave2.z, ocean->wave2.w};
        out["wave3"] = {ocean->wave3.x, ocean->wave3.y, ocean->wave3.z, ocean->wave3.w};
        out["wave4"] = {ocean->wave4.x, ocean->wave4.y, ocean->wave4.z, ocean->wave4.w};
        out["wave_height"] = ocean->wave_height;
        out["grid_resolution"] = ocean->grid_resolution;
        if (ocean->bump)
        {
            std::string n = assets::AssetManager::instance().nameForTexture(ocean->bump);
            if (!n.empty()) out["bump_texture"] = n;
        }
        if (ocean->foam)
        {
            std::string n = assets::AssetManager::instance().nameForTexture(ocean->foam);
            if (!n.empty()) out["foam_texture"] = n;
        }
    }
    else if (node->get_type() == NT_WATER)
    {
        WaterNode* water = static_cast<WaterNode*>(node);
        out["type"] = "water";
        out["size"] = water->get_size();
        out["water_color"] = {water->water_color.x, water->water_color.y, water->water_color.z};
        out["wave_speed"] = water->wave_speed;
        out["distortion"] = water->distortion;
        out["wave_tiling"] = water->wave_tiling;
        out["color_mix"] = water->color_mix;
    }
    else if (node->get_type() == NT_MIRROR)
    {
        MirrorNode* mirror = static_cast<MirrorNode*>(node);
        out["type"] = "mirror";
        out["size"] = mirror->get_size();
        out["tint"] = {mirror->tint.x, mirror->tint.y, mirror->tint.z};
        out["reflectivity"] = mirror->reflectivity;
    }
    else if (node->get_type() == NT_GRASSSYSTEM)
    {
        GrassSystemNode* grass = static_cast<GrassSystemNode*>(node);
        out["type"] = "grass_system";
        out["max_clumps"] = grass->max_clumps();
        out["grass_type"] = grass->grass_type() == GrassSystemNode::GrassType::TriCross ? "tricross"
                             : grass->grass_type() == GrassSystemNode::GrassType::Cross  ? "cross"
                                                                                          : "single";
        out["wind_dir"] = {grass->wind_dir().x, grass->wind_dir().y, grass->wind_dir().z};
        out["wind_strength"] = grass->wind_strength();
        out["wind_speed"] = grass->wind_speed();
        out["cutout"] = grass->cutout();
        out["light_dir"] = {grass->light_dir().x, grass->light_dir().y, grass->light_dir().z};
        out["light_color"] = {grass->light_color().x, grass->light_color().y, grass->light_color().z};
        out["ambient"] = grass->ambient();
        if (grass->texture)
        {
            std::string n = assets::AssetManager::instance().nameForTexture(grass->texture);
            if (!n.empty()) out["texture"] = n;
        }
        json clumps = json::array();
        for (const GrassSystemNode::Clump& c : grass->clumps())
        {
            json cj;
            cj["pos"] = {c.pos.x, c.pos.y, c.pos.z};
            cj["size"] = {c.size.x, c.size.y};
            cj["color"] = {c.color.x, c.color.y, c.color.z, c.color.w};
            clumps.push_back(cj);
        }
        out["clumps"] = clumps;
    }
    else if (node->get_type() == NT_TREESYSTEM)
    {
        TreeSystemNode* trees = static_cast<TreeSystemNode*>(node);
        out["type"] = "tree_system";
        out["max_trees"] = trees->max_trees();
        out["atlas_cols"] = trees->atlas_cols();
        out["atlas_rows"] = trees->atlas_rows();
        out["wind_dir"] = {trees->wind_dir().x, trees->wind_dir().y, trees->wind_dir().z};
        out["wind_strength"] = trees->wind_strength();
        out["wind_speed"] = trees->wind_speed();
        out["cutout"] = trees->cutout();
        out["light_dir"] = {trees->light_dir().x, trees->light_dir().y, trees->light_dir().z};
        out["light_color"] = {trees->light_color().x, trees->light_color().y, trees->light_color().z};
        out["ambient"] = trees->ambient();
        if (trees->texture)
        {
            std::string n = assets::AssetManager::instance().nameForTexture(trees->texture);
            if (!n.empty()) out["texture"] = n;
        }
        json treeList = json::array();
        for (const TreeSystemNode::Tree& t : trees->trees())
        {
            json tj;
            tj["pos"] = {t.pos.x, t.pos.y, t.pos.z};
            tj["size"] = {t.size.x, t.size.y};
            tj["color"] = {t.color.x, t.color.y, t.color.z, t.color.w};
            tj["atlas_col"] = t.atlasCol;
            tj["atlas_row"] = t.atlasRow;
            treeList.push_back(tj);
        }
        out["trees"] = treeList;
    }
    else if (node->get_type() == NT_PARTICLESYSTEM)
    {
        ParticleSystemNode* ps = static_cast<ParticleSystemNode*>(node);
        out["type"] = "particle_system";
        out["max_particles"] = ps->max_particles(); // creation-only, see the node's own comment
        out["blend"] = ps->blend == ParticleBlendMode::Additive ? "additive"
                       : ps->blend == ParticleBlendMode::Multiply ? "multiply"
                       : ps->blend == ParticleBlendMode::Screen   ? "screen"
                                                                   : "alpha";
        if (ps->texture)
        {
            std::string n = assets::AssetManager::instance().nameForTexture(ps->texture);
            if (!n.empty()) out["texture"] = n;
        }

        out["emission_mode"] = ps->emission_mode() == EmissionMode::Burst      ? "burst"
                                : ps->emission_mode() == EmissionMode::OneShot ? "one_shot"
                                : ps->emission_mode() == EmissionMode::Pulse   ? "pulse"
                                                                                : "continuous";
        out["emission_rate"] = ps->emission_rate();
        out["burst_count"] = ps->burst_count();
        out["burst_interval"] = ps->burst_interval();
        out["one_shot_count"] = ps->one_shot_count();
        out["pulse_rate"] = ps->pulse_rate();
        out["particles_per_pulse"] = ps->particles_per_pulse();

        out["emitter_shape"] = ps->emitter_shape() == EmitterShape::Sphere  ? "sphere"
                                : ps->emitter_shape() == EmitterShape::Box  ? "box"
                                : ps->emitter_shape() == EmitterShape::Cone ? "cone"
                                : ps->emitter_shape() == EmitterShape::Circle ? "circle"
                                : ps->emitter_shape() == EmitterShape::Ring   ? "ring"
                                                                               : "point";
        out["shape_radius"] = ps->shape_radius();
        out["shape_inner_radius"] = ps->shape_inner_radius();
        out["shape_cone_angle_deg"] = ps->shape_cone_angle_deg();
        Vec3 boxSize = ps->shape_box_size();
        out["shape_box_size"] = {boxSize.x, boxSize.y, boxSize.z};

        Vec3 offset = ps->emission_offset();
        out["emission_offset"] = {offset.x, offset.y, offset.z};
        Vec3 dir = ps->emission_direction();
        out["emission_direction"] = {dir.x, dir.y, dir.z};
        out["spread_angle_deg"] = ps->spread_angle_deg();

        out["lifetime_min"] = ps->lifetime_min();
        out["lifetime_max"] = ps->lifetime_max();
        out["speed_min"] = ps->speed_min();
        out["speed_max"] = ps->speed_max();
        Vec2 sizeStart = ps->size_start(), sizeEnd = ps->size_end();
        out["size_start"] = {sizeStart.x, sizeStart.y};
        out["size_end"] = {sizeEnd.x, sizeEnd.y};
        Vec4 colorStart = ps->color_start(), colorEnd = ps->color_end();
        out["color_start"] = {colorStart.x, colorStart.y, colorStart.z, colorStart.w};
        out["color_end"] = {colorEnd.x, colorEnd.y, colorEnd.z, colorEnd.w};
        out["rot_speed_min"] = ps->rot_speed_min();
        out["rot_speed_max"] = ps->rot_speed_max();

        Vec3 gravity = ps->gravity();
        out["gravity"] = {gravity.x, gravity.y, gravity.z};
        out["drag"] = ps->drag();
        out["duration"] = ps->duration();
        out["loop"] = ps->loop();

        if (ps->use_atlas())
        {
            out["atlas_cols"] = ps->atlas_cols();
            out["atlas_rows"] = ps->atlas_rows();
        }
    }
    else if (node->get_type() == NT_SKINNEDMESH)
    {
        SkinnedMeshInstance* sk = static_cast<SkinnedMeshInstance*>(node);
        out["type"] = "skinned_mesh";
        // always asset-backed (no blank/primitive skeletal mesh) — materials
        // come from the file's own MATS chunk, not user-edited, same "nothing
        // else to save beyond which asset it is" reasoning as an imported
        // static/morph mesh above. Attached .anim files are NOT saved here —
        // they're a property of the shared asset, reapplied by
        // AssetImporter::LoadProjectAssets() on project open (see
        // AssetEntry::targetMeshAsset), not of this particular instance.
        out["asset"] = sk->get_asset_name();
        const std::string& clip = sk->animation().layer(0).current();
        if (!clip.empty()) out["current_clip"] = clip;
    }
    else if (node->get_type() == NT_WAYPOINT)
    {
        WayPointNode* wp = static_cast<WayPointNode*>(node);
        out["type"] = "waypoint";
        out["closed"] = wp->closed;
        json points = json::array();
        for (const Vec3& p : wp->points())
            points.push_back({p.x, p.y, p.z});
        out["points"] = points;
    }
    else
    {
        out["type"] = "node3d";
    }

    if (!node->tag.empty()) out["tag"] = node->tag;
    if (!node->visible) out["visible"] = false;
    if (!node->active) out["active"] = false;

    Vec3 pos = n3d->get_position();
    Vec3 euler = n3d->get_euler() * (180.f / 3.14159265f);
    Vec3 scale = n3d->get_scale();
    out["position"] = {pos.x, pos.y, pos.z};
    out["euler_deg"] = {euler.x, euler.y, euler.z};
    out["scale"] = {scale.x, scale.y, scale.z};

    out["children"] = json::array();
    for (Node* child : node->get_children())
    {
        json childJson;
        SaveNode(child, childJson, activeCamera);
        if (!childJson.empty()) out["children"].push_back(childJson);
    }
}

Vec2 ReadVec2(const json& j, const char* key, const Vec2& def)
{
    if (!j.contains(key) || !j[key].is_array() || j[key].size() != 2) return def;
    return Vec2(j[key][0].get<float>(), j[key][1].get<float>());
}

Vec3 ReadVec3(const json& j, const char* key, const Vec3& def)
{
    if (!j.contains(key) || !j[key].is_array() || j[key].size() != 3) return def;
    return Vec3(j[key][0].get<float>(), j[key][1].get<float>(), j[key][2].get<float>());
}

Vec4 ReadVec4(const json& j, const char* key, const Vec4& def)
{
    if (!j.contains(key) || !j[key].is_array() || j[key].size() != 4) return def;
    return Vec4(j[key][0].get<float>(), j[key][1].get<float>(), j[key][2].get<float>(), j[key][3].get<float>());
}

// Load-side counterpart of SaveMaterialFields() — constructs (and
// Scene-owns) the right Material subclass from a "material" json object.
Material* LoadMaterialFields(const json& mj, Scene& scene)
{
    Vec3 color = ReadVec3(mj, "color", Vec3(1.f, 1.f, 1.f));
    std::string kind = mj.value("kind", std::string("basic"));

    Material* mat = nullptr;
    if (kind == "reflective")
    {
        ReflectiveMaterial* refl = scene.own_material(new ReflectiveMaterial(color));
        refl->reflectivity = mj.value("reflectivity", 0.6f);
        mat = refl;
    }
    else if (kind == "pbr")
    {
        PBRMaterial* pbr = scene.own_material(new PBRMaterial(color));
        pbr->metallic = mj.value("metallic", 0.f);
        pbr->roughness = mj.value("roughness", 0.5f);
        mat = pbr;
    }
    else
    {
        mat = scene.create_material(color.x, color.y, color.z);
    }
    mat->double_sided = mj.value("double_sided", false);
    mat->unlit = mj.value("unlit", false);
    return mat;
}

Node* LoadNode(const json& j, Node* parent, Scene& scene)
{
    std::string name = j.value("name", std::string("Node"));
    std::string type = j.value("type", std::string("node3d"));

    // Behavior isn't a Node3D — no position/euler/scale to apply at the
    // tail every other branch below shares, so it's handled completely
    // separately and returns early instead of falling into that tail.
    if (type == "behavior")
    {
        std::string kind = j.value("behavior_kind", std::string());
        Behavior* b = nullptr;
        if (kind == "free_fly")
        {
            FreeFlyBehavior* ff = parent->create_child<FreeFlyBehavior>(name);
            ff->set_move_speed(j.value("move_speed", 8.f));
            ff->set_sprint_multiplier(j.value("sprint", 3.f));
            ff->set_mouse_sensitivity(j.value("sensitivity", 0.15f));
            b = ff;
        }
        else if (kind == "orbit")
        {
            OrbitBehavior* ob = parent->create_child<OrbitBehavior>(name);
            ob->set_pivot(ReadVec3(j, "pivot", Vec3(0.f, 0.f, 0.f)));
            ob->set_distance(j.value("distance", 10.f));
            ob->set_sensitivity(j.value("sensitivity", 0.25f));
            ob->set_zoom_speed(j.value("zoom_speed", 1.5f));
            ob->set_distance_limits(j.value("min_dist", 1.f), j.value("max_dist", 500.f));
            b = ob;
        }
        else if (kind == "follow")
        {
            FollowBehavior* fb = parent->create_child<FollowBehavior>(name);
            fb->set_offset(ReadVec3(j, "offset", Vec3(0.f, 4.f, 10.f)));
            fb->set_smooth(j.value("smooth", 6.f));
            fb->set_look_at(j.value("look_at", true));
            b = fb;
        }
        else if (kind == "oscillate")
        {
            OscillateBehavior* osc = parent->create_child<OscillateBehavior>(name);
            osc->set_axis(ReadVec3(j, "axis", Vec3(0.f, 1.f, 0.f)));
            osc->set_amplitude(j.value("amplitude", 1.f));
            osc->set_frequency(j.value("frequency", 0.5f));
            b = osc;
        }
        else if (kind == "rotator")
        {
            RotatorBehavior* rot = parent->create_child<RotatorBehavior>(name);
            rot->set_axis(ReadVec3(j, "axis", Vec3(0.f, 1.f, 0.f)));
            rot->set_speed(j.value("speed", 45.f));
            b = rot;
        }
        else if (kind == "maya")
        {
            MayaBehavior* maya = parent->create_child<MayaBehavior>(name);
            maya->set_target_point(ReadVec3(j, "target", Vec3(0.f, 0.f, 0.f)));
            maya->set_distance(j.value("distance", 12.f));
            maya->set_distance_limits(j.value("min_dist", 0.5f), j.value("max_dist", 1000.f));
            maya->set_orbit_speed(j.value("orbit_speed", 0.4f));
            maya->set_pan_speed(j.value("pan_speed", 0.05f));
            maya->set_zoom_speed(j.value("zoom_speed", 1.f));
            b = maya;
        }
        else if (kind == "character")
        {
            CharacterBehavior* ch = parent->create_child<CharacterBehavior>(name);
            ch->set_radius(ReadVec3(j, "radius", Vec3(0.4f, 0.9f, 0.4f)));
            ch->set_eye_offset(j.value("eye_offset", 1.7f));
            ch->set_ground_y(j.value("ground_y", 0.f));
            ch->set_third_person(j.value("boom", 0.f));
            ch->set_turn_speed(j.value("turn_speed", 140.f));
            ch->set_mouse_sensitivity(j.value("sensitivity", 0.15f));
            ch->set_speeds(j.value("forward_speed", 6.f), j.value("backward_speed", 4.5f));
            ch->set_sprint_multiplier(j.value("sprint", 2.f));
            ch->set_gravity(j.value("gravity", 20.f));
            ch->set_jump_speed(j.value("jump_speed", 7.f));
            ch->set_ground_snap(j.value("ground_snap", 0.5f));
            ch->set_mouse_look(j.value("mouse_look", true));
            b = ch;
        }

        if (!b) return nullptr; // unknown/corrupt behavior_kind

        b->enabled = j.value("enabled", true);
        b->tag = j.value("tag", std::string());
        b->visible = j.value("visible", true);
        b->active = j.value("active", true);

        if (j.contains("children") && j["children"].is_array())
            for (const json& childJson : j["children"])
                LoadNode(childJson, b, scene);

        return b;
    }

    Node3D* node = nullptr;
    if (type == "mesh" && j.contains("asset"))
    {
        MeshInstance* mi = CreateAssetMeshInstance(parent, name, j["asset"].get<std::string>());
        if (mi) mi->cast_shadow = j.value("cast_shadow", true);
        if (MorphMeshInstance* morph = dynamic_cast<MorphMeshInstance*>(mi))
        {
            if (j.contains("morph_clips") && j["morph_clips"].is_array())
                for (const json& cj : j["morph_clips"])
                    morph->add_clip(cj.value("name", std::string()), cj.value("first", 0), cj.value("last", 0),
                                    cj.value("fps", 10.f), cj.value("loop", true));
            if (j.contains("morph_current_clip")) morph->play(j["morph_current_clip"].get<std::string>(), 0.f);
        }
        node = mi;
    }
    else if (type == "mesh")
    {
        std::string primName = j.value("primitive", std::string("cube"));
        PrimitiveType prim = PrimitiveType::Cube;
        if (primName == "sphere") prim = PrimitiveType::Sphere;
        else if (primName == "plane") prim = PrimitiveType::Plane;
        else if (primName == "cylinder") prim = PrimitiveType::Cylinder;
        else if (primName == "cone") prim = PrimitiveType::Cone;
        else if (primName == "capsule") prim = PrimitiveType::Capsule;
        else if (primName == "torus") prim = PrimitiveType::Torus;
        else if (primName == "heightfield") prim = PrimitiveType::Heightfield;

        // absent/old-format "dims" means a scene file saved before dims
        // (or before segment counts specifically) were persisted — fall
        // back to that shape's own defaults, same as every primitive
        // created before this existed
        MeshInstance* mi;
        if (j.contains("dims") && j["dims"].is_object())
        {
            const json& dj = j["dims"];
            PrimitiveDims dims(dj.value("x", 1.f), dj.value("y", 1.f), dj.value("z", 1.f), dj.value("seg_a", 0),
                              dj.value("seg_b", 0), dj.value("uv_tiles", 1.f),
                              dj.value("heightmap", std::string()), dj.value("height_scale", 5.f));
            PrimitiveDims def = DefaultPrimitiveDims(prim);
            if (dims.segments_a <= 0) dims.segments_a = def.segments_a;
            if (dims.segments_b <= 0) dims.segments_b = def.segments_b;
            mi = CreatePrimitiveMeshInstance(parent, prim, name, &dims);
        }
        else
        {
            mi = CreatePrimitiveMeshInstance(parent, prim, name);
        }
        mi->cast_shadow = j.value("cast_shadow", true);
        if (j.contains("material")) mi->set_material(LoadMaterialFields(j["material"], scene));
        node = mi;
    }
    else if (type == "terrain")
    {
        TerrainNode* terrain = parent->create_child<TerrainNode>(name);
        terrain->cast_shadow = j.value("cast_shadow", true);
        std::string heightmap = j.value("heightmap", std::string());
        if (!heightmap.empty() && j.contains("dims") && j["dims"].is_object())
        {
            const json& dj = j["dims"];
            terrain->load_heightmap(heightmap.c_str(), dj.value("x", 100.f), dj.value("y", 20.f),
                                    dj.value("z", 100.f), dj.value("tex_u", 1.f), dj.value("tex_v", 1.f));
        }
        if (j.contains("material")) terrain->set_material(LoadMaterialFields(j["material"], scene));
        node = terrain;
    }
    else if (type == "terrain_lod")
    {
        TerrainLodNode* lod = parent->create_child<TerrainLodNode>(name, j.value("max_lod", 4),
                                                                   j.value("patch_size", 17));
        lod->cast_shadow = j.value("cast_shadow", true);
        std::string heightmap = j.value("heightmap", std::string());
        if (!heightmap.empty())
        {
            lod->load_heightmap(heightmap.c_str(), j.value("height_scale", 30.f),
                                j.value("smooth_factor", 1));
            lod->set_texture_scale(j.value("texture_scale", 1.f));
        }
        if (j.contains("material")) lod->set_material(LoadMaterialFields(j["material"], scene));
        node = lod;
    }
    else if (type == "tiled_terrain")
    {
        TiledTerrainNode* tiled = parent->create_child<TiledTerrainNode>(
            j.value("tiles_in_side", 8), j.value("patch_len", 1.f), j.value("tiles_per_patch", 1),
            (u8)j.value("default_tile", 0), name);
        tiled->cast_shadow = j.value("cast_shadow", true);
        u32 mapW = j.value("map_w", 0u), mapH = j.value("map_h", 0u);
        if (mapW > 0 && mapH > 0 && j.contains("tiles") && j["tiles"].is_array())
        {
            std::vector<u8> data;
            data.reserve((size_t)mapW * mapH);
            for (const json& t : j["tiles"]) data.push_back((u8)t.get<int>());
            if (data.size() == (size_t)mapW * mapH) tiled->load_tilemap(mapW, mapH, data.data());
        }
        if (j.contains("material")) tiled->set_material(LoadMaterialFields(j["material"], scene));
        node = tiled;
    }
    else if (type == "infinite_terrain")
    {
        InfiniteTerrainNode* inf = parent->create_child<InfiniteTerrainNode>(name);
        std::string heightmap = j.value("heightmap", std::string());
        if (!heightmap.empty())
        {
            inf->load_base_heightmap(heightmap.c_str(), j.value("height_scale", 100.f));
            inf->configure(j.value("visible_half", 4), j.value("verts_per_patch", 33),
                           j.value("patch_world", 64.f), j.value("heightmap_world", 1024.f));
        }
        if (j.contains("material")) inf->set_material(LoadMaterialFields(j["material"], scene));
        node = inf;
    }
    else if (type == "terrain_paging")
    {
        TerrainPagingNode* paging = parent->create_child<TerrainPagingNode>(name);
        paging->set_page_size(j.value("page_size", 129));
        paging->set_cell_size(j.value("cell_size", 256.f));
        paging->set_load_radius(j.value("load_radius", 500.f));
        paging->set_hold_radius(j.value("hold_radius", 700.f));
        paging->set_prewarm(j.value("prewarm", true));
        paging->set_max_pixel_error(j.value("max_pixel_error", 3.f));
        paging->set_debug_colors(j.value("debug_colors", false));
        if (j.value("bounded", false))
            paging->set_extent(j.value("extent_min_x", 0), j.value("extent_min_y", 0),
                               j.value("extent_max_x", 0), j.value("extent_max_y", 0));
        else
            paging->set_infinite();
        gl::Texture* diffuse = j.contains("diffuse_texture")
                                   ? assets::AssetManager::instance().getTexture(
                                         j["diffuse_texture"].get<std::string>().c_str())
                                   : nullptr;
        gl::Texture* detail = j.contains("detail_texture")
                                  ? assets::AssetManager::instance().getTexture(
                                        j["detail_texture"].get<std::string>().c_str())
                                  : nullptr;
        paging->set_texture(diffuse, detail, j.value("detail_scale", 40.f));
        // set_heightmap() must run AFTER set_extent()/set_cell_size() above —
        // its height function closes over the extent/cell size at call time
        // (see TerrainPagingNode::set_heightmap()'s own comment)
        if (j.contains("heightmap"))
            paging->set_heightmap(j["heightmap"].get<std::string>().c_str(), j.value("heightmap_min", 0.f),
                                  j.value("heightmap_max", 100.f));
        paging->set_fog(j.value("fog_enabled", false));
        Vec3 fogColor = ReadVec3(j, "fog_color", Vec3(0.62f, 0.72f, 0.82f));
        paging->set_fog_color(fogColor.x, fogColor.y, fogColor.z);
        paging->set_fog_range(j.value("fog_start", 400.f), j.value("fog_end", 1600.f));
        node = paging;
    }
    else if (type == "camera")
    {
        Camera3D* cam = CreateCamera(parent, name);
        if (j.value("orthographic", false))
            cam->set_orthographic(j.value("ortho_size", 5.f), j.value("near", 0.1f), j.value("far", 1000.f));
        else
            cam->set_perspective(j.value("fov", 60.f), j.value("near", 0.1f), j.value("far", 1000.f));
        if (j.value("active_camera", false)) scene.set_active_camera(cam);
        node = cam;
    }
    else if (type == "point_light" || type == "spot_light")
    {
        LightNode* light =
            type == "point_light" ? (LightNode*)CreatePointLight(parent, name) : (LightNode*)CreateSpotLight(parent, name);
        light->color = ReadVec3(j, "color", Vec3(1.f, 1.f, 1.f));
        light->intensity = j.value("intensity", 1.f);
        light->cast_shadows = j.value("cast_shadows", false);
        light->shadow_resolution = j.value("shadow_resolution", 512);
        if (type == "point_light") static_cast<PointLight*>(light)->range = j.value("range", 15.f);
        else
        {
            SpotLight* spot = static_cast<SpotLight*>(light);
            spot->range = j.value("range", 25.f);
            spot->inner_angle = j.value("inner_angle_deg", 20.f) * (3.14159265f / 180.f);
            spot->outer_angle = j.value("outer_angle_deg", 31.5f) * (3.14159265f / 180.f);
        }
        node = light;
    }
    else if (type == "lens_flare")
    {
        LensFlareNode* flare = parent->create_child<LensFlareNode>(name);
        flare->init_default_flares();
        flare->set_enabled(j.value("enabled", true));
        flare->set_sun_color(ReadVec3(j, "sun_color", Vec3(1.f, 1.f, 1.f)));
        node = flare;
    }
    else if (type == "billboard")
    {
        BillboardNode* bb = parent->create_child<BillboardNode>(name);
        if (j.contains("size") && j["size"].is_array() && j["size"].size() == 2)
            bb->set_size(j["size"][0].get<float>(), j["size"][1].get<float>());
        if (j.contains("color") && j["color"].is_array() && j["color"].size() == 4)
            bb->set_color(Vec4(j["color"][0].get<float>(), j["color"][1].get<float>(), j["color"][2].get<float>(),
                               j["color"][3].get<float>()));
        if (j.contains("uv_rect") && j["uv_rect"].is_array() && j["uv_rect"].size() == 4)
            bb->set_uv_rect(j["uv_rect"][0].get<float>(), j["uv_rect"][1].get<float>(),
                            j["uv_rect"][2].get<float>(), j["uv_rect"][3].get<float>());
        std::string viewMode = j.value("view_mode", std::string("free"));
        bb->set_view_mode(viewMode == "upright" ? BillboardViewMode::Upright
                          : viewMode == "fixed"  ? BillboardViewMode::Fixed
                                                  : BillboardViewMode::Free);
        std::string blendStr = j.value("blend", std::string("additive"));
        bb->blend = blendStr == "alpha"      ? ParticleBlendMode::Alpha
                    : blendStr == "multiply" ? ParticleBlendMode::Multiply
                    : blendStr == "screen"   ? ParticleBlendMode::Screen
                                              : ParticleBlendMode::Additive;
        bb->depthTest = j.value("depth_test", true);
        if (j.contains("texture"))
            bb->texture = assets::AssetManager::instance().getTexture(j["texture"].get<std::string>().c_str());
        node = bb;
    }
    else if (type == "ocean")
    {
        OceanNode* ocean = parent->create_child<OceanNode>(name);
        ocean->set_size(j.value("size", 50.f));
        ocean->ocean_color = ReadVec4(j, "ocean_color", Vec4(0.02f, 0.22f, 0.30f, 1.f));
        ocean->color_blend = j.value("color_blend", 0.25f);
        ocean->bump_strength = j.value("bump_strength", 0.02f);
        ocean->bump_uv_scale = j.value("bump_uv_scale", 12.f);
        ocean->wind_force = j.value("wind_force", 0.02f);
        if (j.contains("wind_dir") && j["wind_dir"].is_array() && j["wind_dir"].size() == 2)
            ocean->wind_dir = Vec2(j["wind_dir"][0].get<float>(), j["wind_dir"][1].get<float>());
        ocean->depth_scale = j.value("depth_scale", 25.f);
        ocean->shore_fade = j.value("shore_fade", 1.6f);
        ocean->foam_range = j.value("foam_range", 5.f);
        ocean->foam_scale = j.value("foam_scale", 0.05f);
        ocean->foam_speed = j.value("foam_speed", 0.04f);
        ocean->foam_intensity = j.value("foam_intensity", 0.7f);
        ocean->wave1 = ReadVec4(j, "wave1", ocean->wave1);
        ocean->wave2 = ReadVec4(j, "wave2", ocean->wave2);
        ocean->wave3 = ReadVec4(j, "wave3", ocean->wave3);
        ocean->wave4 = ReadVec4(j, "wave4", ocean->wave4);
        ocean->wave_height = j.value("wave_height", 0.06f);
        ocean->grid_resolution = j.value("grid_resolution", 200);
        if (j.contains("bump_texture"))
            ocean->bump = assets::AssetManager::instance().getTexture(j["bump_texture"].get<std::string>().c_str());
        if (j.contains("foam_texture"))
            ocean->foam = assets::AssetManager::instance().getTexture(j["foam_texture"].get<std::string>().c_str());
        node = ocean;
    }
    else if (type == "water")
    {
        WaterNode* water = parent->create_child<WaterNode>(name);
        water->set_size(j.value("size", 50.f));
        water->water_color = ReadVec3(j, "water_color", Vec3(0.10f, 0.30f, 0.35f));
        water->wave_speed = j.value("wave_speed", 0.03f);
        water->distortion = j.value("distortion", 0.012f);
        water->wave_tiling = j.value("wave_tiling", 6.f);
        water->color_mix = j.value("color_mix", 0.18f);
        node = water;
    }
    else if (type == "mirror")
    {
        MirrorNode* mirror = parent->create_child<MirrorNode>(name);
        mirror->set_size(j.value("size", 50.f));
        mirror->tint = ReadVec3(j, "tint", Vec3(0.05f, 0.05f, 0.06f));
        mirror->reflectivity = j.value("reflectivity", 0.15f);
        node = mirror;
    }
    else if (type == "grass_system")
    {
        std::string typeName = j.value("grass_type", std::string("cross"));
        GrassSystemNode::GrassType gtype = typeName == "tricross" ? GrassSystemNode::GrassType::TriCross
                                           : typeName == "single"  ? GrassSystemNode::GrassType::Single
                                                                    : GrassSystemNode::GrassType::Cross;
        int maxClumps = j.value("max_clumps", 4000);
        GrassSystemNode* grass = parent->create_child<GrassSystemNode>(name, maxClumps, gtype);
        grass->set_wind(ReadVec3(j, "wind_dir", Vec3(1.f, 0.f, 0.3f)), j.value("wind_strength", 0.12f),
                        j.value("wind_speed", 1.8f));
        grass->set_cutout(j.value("cutout", 0.5f));
        grass->set_light(ReadVec3(j, "light_dir", Vec3(-0.5f, -1.f, -0.35f)),
                         ReadVec3(j, "light_color", Vec3(1.f, 1.f, 1.f)), j.value("ambient", 0.4f));
        if (j.contains("texture"))
            grass->texture = assets::AssetManager::instance().getTexture(j["texture"].get<std::string>().c_str());
        if (j.contains("clumps") && j["clumps"].is_array())
        {
            std::vector<GrassSystemNode::Clump> clumps;
            for (const json& cj : j["clumps"])
            {
                GrassSystemNode::Clump c;
                c.pos = ReadVec3(cj, "pos", Vec3(0.f, 0.f, 0.f));
                if (cj.contains("size") && cj["size"].is_array() && cj["size"].size() == 2)
                    c.size = Vec2(cj["size"][0].get<float>(), cj["size"][1].get<float>());
                c.color = ReadVec4(cj, "color", Vec4(1.f, 1.f, 1.f, 1.f));
                clumps.push_back(c);
            }
            grass->set_clumps(clumps);
            grass->build();
        }
        node = grass;
    }
    else if (type == "tree_system")
    {
        int maxTrees = j.value("max_trees", 4000);
        TreeSystemNode* trees = parent->create_child<TreeSystemNode>(name, maxTrees);
        trees->set_atlas_grid(j.value("atlas_cols", 1), j.value("atlas_rows", 1));
        trees->set_wind(ReadVec3(j, "wind_dir", Vec3(1.f, 0.f, 0.3f)), j.value("wind_strength", 0.04f),
                        j.value("wind_speed", 0.8f));
        trees->set_cutout(j.value("cutout", 0.5f));
        trees->set_light(ReadVec3(j, "light_dir", Vec3(-0.5f, -1.f, -0.35f)),
                         ReadVec3(j, "light_color", Vec3(1.f, 1.f, 1.f)), j.value("ambient", 0.4f));
        if (j.contains("texture"))
            trees->texture = assets::AssetManager::instance().getTexture(j["texture"].get<std::string>().c_str());
        if (j.contains("trees") && j["trees"].is_array())
        {
            std::vector<TreeSystemNode::Tree> treeList;
            for (const json& tj : j["trees"])
            {
                TreeSystemNode::Tree t;
                t.pos = ReadVec3(tj, "pos", Vec3(0.f, 0.f, 0.f));
                t.size = ReadVec2(tj, "size", Vec2(6.f, 8.f));
                t.color = ReadVec4(tj, "color", Vec4(1.f, 1.f, 1.f, 1.f));
                t.atlasCol = tj.value("atlas_col", 0);
                t.atlasRow = tj.value("atlas_row", 0);
                treeList.push_back(t);
            }
            trees->set_trees(treeList);
            trees->build();
        }
        node = trees;
    }
    else if (type == "particle_system")
    {
        int maxParticles = j.value("max_particles", 1000);
        ParticleSystemNode* ps = parent->create_child<ParticleSystemNode>(name, maxParticles);

        std::string blendStr = j.value("blend", std::string("additive"));
        ps->blend = blendStr == "alpha"      ? ParticleBlendMode::Alpha
                    : blendStr == "multiply" ? ParticleBlendMode::Multiply
                    : blendStr == "screen"   ? ParticleBlendMode::Screen
                                              : ParticleBlendMode::Additive;
        if (j.contains("texture"))
            ps->texture = assets::AssetManager::instance().getTexture(j["texture"].get<std::string>().c_str());

        std::string emissionStr = j.value("emission_mode", std::string("continuous"));
        if (emissionStr == "burst")
            ps->setBurst(j.value("burst_count", 10), j.value("burst_interval", 1.f));
        else if (emissionStr == "one_shot")
            ps->setOneShot(j.value("one_shot_count", 10));
        else if (emissionStr == "pulse")
            ps->setPulse(j.value("pulse_rate", 1.f), j.value("particles_per_pulse", 5));
        else
            ps->setContinuous(j.value("emission_rate", 10.f));

        std::string shapeStr = j.value("emitter_shape", std::string("point"));
        if (shapeStr == "sphere") ps->setShapeSphere(j.value("shape_radius", 1.f));
        else if (shapeStr == "box") ps->setShapeBox(ReadVec3(j, "shape_box_size", Vec3(1.f, 1.f, 1.f)));
        else if (shapeStr == "cone")
            ps->setShapeCone(j.value("shape_cone_angle_deg", 45.f), j.value("shape_radius", 0.f));
        else if (shapeStr == "circle") ps->setShapeCircle(j.value("shape_radius", 1.f));
        else if (shapeStr == "ring")
            ps->setShapeRing(j.value("shape_radius", 1.f), j.value("shape_inner_radius", 0.5f));
        else ps->setShapePoint();

        ps->setEmissionOffset(ReadVec3(j, "emission_offset", Vec3(0.f, 0.f, 0.f)));
        ps->setEmissionDirection(ReadVec3(j, "emission_direction", Vec3(0.f, 1.f, 0.f)));
        ps->setSpreadAngle(j.value("spread_angle_deg", 0.f));

        ps->setLifetime(j.value("lifetime_min", 1.f), j.value("lifetime_max", 3.f));
        ps->setSpeed(j.value("speed_min", 1.f), j.value("speed_max", 5.f));
        ps->setSize(ReadVec2(j, "size_start", Vec2(0.5f, 0.5f)), ReadVec2(j, "size_end", Vec2(0.1f, 0.1f)));
        ps->setColor(ReadVec4(j, "color_start", Vec4(1.f, 1.f, 1.f, 1.f)),
                     ReadVec4(j, "color_end", Vec4(1.f, 1.f, 1.f, 0.f)));
        ps->setRotationSpeed(j.value("rot_speed_min", 0.f), j.value("rot_speed_max", 0.f));

        ps->setGravity(ReadVec3(j, "gravity", Vec3(0.f, 0.f, 0.f)));
        ps->setDrag(j.value("drag", 0.f));
        ps->setDuration(j.value("duration", -1.f));
        ps->setLoop(j.value("loop", true));

        if (j.contains("atlas_cols") && j.contains("atlas_rows"))
            ps->setAtlasGrid(j.value("atlas_cols", 1), j.value("atlas_rows", 1));

        // _ready()->play() hasn't run yet at this point — Scene::update()
        // is what calls propagate_ready() on the whole tree, and that
        // only happens on the next frame, well after LoadNode has already
        // applied every field above AND the generic position/euler/scale
        // block further down runs. So play()'s one-shot-burst-on-first-
        // play check (see ParticleSystemNode::play()) already sees the
        // correct saved mode and the correct final transform — no need to
        // force a replay here (and doing it here would be wrong: it'd
        // fire a OneShot burst before the node's real position is set).
        node = ps;
    }
    else if (type == "skinned_mesh")
    {
        // CreateAssetSkinnedMeshInstance() returns nullptr if the asset
        // isn't a resident SkinnedMesh (e.g. missing/renamed import, or
        // LoadProjectAssets hasn't run yet) — the unified `if (!node)
        // return nullptr` check further down catches that, same as a
        // missing plain mesh asset above.
        SkinnedMeshInstance* sk = CreateAssetSkinnedMeshInstance(parent, name, j.value("asset", std::string()));
        if (sk && j.contains("current_clip")) sk->animation().play(j["current_clip"].get<std::string>());
        node = sk;
    }
    else if (type == "waypoint")
    {
        WayPointNode* wp = parent->create_child<WayPointNode>(name);
        wp->closed = j.value("closed", false);
        if (j.contains("points") && j["points"].is_array())
        {
            std::vector<Vec3> pts;
            for (const json& pj : j["points"])
                pts.push_back(Vec3(pj[0].get<float>(), pj[1].get<float>(), pj[2].get<float>()));
            wp->set_points(pts);
        }
        node = wp;
    }
    else
    {
        node = parent->create_child<Node3D>(name);
    }

    if (!node) return nullptr; // e.g. an "asset" mesh whose file isn't registered in AssetManager (missing/renamed import)

    node->tag = j.value("tag", std::string());
    node->visible = j.value("visible", true);
    node->active = j.value("active", true);

    node->set_position(ReadVec3(j, "position", Vec3(0.f, 0.f, 0.f)));
    Vec3 eulerDeg = ReadVec3(j, "euler_deg", Vec3(0.f, 0.f, 0.f));
    node->set_euler(eulerDeg * (3.14159265f / 180.f));
    node->set_scale(ReadVec3(j, "scale", Vec3(1.f, 1.f, 1.f)));

    if (j.contains("children") && j["children"].is_array())
        for (const json& childJson : j["children"])
            LoadNode(childJson, node, scene);

    return node;
}
} // namespace

const char* PrimitiveTypeName(PrimitiveType type)
{
    switch (type)
    {
        case PrimitiveType::Cube: return "cube";
        case PrimitiveType::Sphere: return "sphere";
        case PrimitiveType::Plane: return "plane";
        case PrimitiveType::Cylinder: return "cylinder";
        case PrimitiveType::Cone: return "cone";
        case PrimitiveType::Capsule: return "capsule";
        case PrimitiveType::Torus: return "torus";
        case PrimitiveType::Heightfield: return "heightfield";
    }
    return "cube";
}

PrimitiveDims DefaultPrimitiveDims(PrimitiveType type)
{
    switch (type)
    {
        case PrimitiveType::Cube: return PrimitiveDims(1.f, 1.f, 1.f);
        case PrimitiveType::Sphere: return PrimitiveDims(0.5f, 0.5f, 0.5f, 16, 24);
        case PrimitiveType::Plane: return PrimitiveDims(2.f, 2.f, 0.f, 1, 1, 1.f);
        case PrimitiveType::Cylinder: return PrimitiveDims(0.5f, 1.f, 0.f, 0, 24);
        case PrimitiveType::Cone: return PrimitiveDims(0.5f, 1.f, 0.f, 0, 24);
        case PrimitiveType::Capsule: return PrimitiveDims(0.4f, 1.f, 0.f, 8, 24);
        case PrimitiveType::Torus: return PrimitiveDims(0.5f, 0.2f, 0.f, 24, 12);
        case PrimitiveType::Heightfield: return PrimitiveDims(1.f, 0.f, 0.f, 0, 0, 1.f, std::string(), 5.f);
    }
    return PrimitiveDims();
}

Mesh* CreatePrimitiveMeshAsset(PrimitiveType type, const std::string& baseName, const PrimitiveDims& dims)
{
    Mesh* mesh = BuildPrimitiveMesh(type, UniqueAssetName(baseName), dims);
    if (!mesh) return nullptr;
    mesh->upload();
    return mesh;
}

MeshInstance* CreatePrimitiveMeshInstance(Node* parent, PrimitiveType type, const std::string& name,
                                          const PrimitiveDims* dims)
{
    PrimitiveDims actualDims = dims ? *dims : DefaultPrimitiveDims(type);
    Mesh* mesh = CreatePrimitiveMeshAsset(type, name, actualDims);
    if (!mesh) return nullptr;

    MeshInstance* inst = parent->create_child<MeshInstance>(name);
    inst->set_mesh(mesh);
    inst->set_primitive_name(PrimitiveTypeName(type));
    inst->primitive_dims = Vec3(actualDims.x, actualDims.y, actualDims.z);
    inst->primitive_seg_a = actualDims.segments_a;
    inst->primitive_seg_b = actualDims.segments_b;
    inst->primitive_uv_tiles = actualDims.uv_tiles;
    inst->primitive_heightmap = actualDims.heightmap;
    inst->primitive_height_scale = actualDims.height_scale;
    return inst;
}

MeshInstance* CreateAssetMeshInstance(Node* parent, const std::string& name, const std::string& assetName)
{
    assets::AssetManager& assets = assets::AssetManager::instance();
    Mesh* mesh = assets.getMesh(assetName.c_str());
    if (!mesh) return nullptr;

    // an MD2/MD3 asset (see AssetImporter::IsMorphMeshFile) has cached
    // keyframe data under its own asset name — build the animated
    // subclass instead of a plain MeshInstance so it deforms from frame 1.
    // MorphMeshInstance deliberately has no own ClassType (see its own
    // header comment — it inherits NT_MESHINSTANCE on purpose), so it must
    // be detected here at CREATE time, not later via as<T>()/is_a().
    if (const MorphKeyframes* anim = assets.getMorphKeyframes(assetName.c_str()))
    {
        MorphMeshInstance* inst = parent->create_child<MorphMeshInstance>(name);
        const MorphTags* tags = assets.getMorphTags(assetName.c_str());
        inst->set_anim_data(mesh, *anim, tags ? *tags : MorphTags());
        inst->set_asset_name(assetName);
        return inst;
    }

    MeshInstance* inst = parent->create_child<MeshInstance>(name);
    inst->set_mesh(mesh);
    inst->set_asset_name(assetName);
    // baked lightmap already encodes static occlusion — no need to also
    // cast a dynamic cascade shadow (matches BSP's own precedent: lightmapped
    // geometry never enters draw_shadow_views). Still user-overridable via
    // the Inspector's own "Cast Shadow" checkbox.
    if (mesh->has_lightmap_uvs()) inst->cast_shadow = false;
    return inst;
}

SkinnedMeshInstance* CreateAssetSkinnedMeshInstance(Node* parent, const std::string& name,
                                                    const std::string& assetName)
{
    assets::AssetManager& assets = assets::AssetManager::instance();
    SkinnedMesh* mesh = assets.getSkinnedMesh(assetName.c_str());
    if (!mesh) return nullptr;

    SkinnedMeshInstance* inst = parent->create_child<SkinnedMeshInstance>(name);
    inst->set_mesh(mesh); // also seeds inst's materials from the mesh's own MATS chunk
    inst->set_asset_name(assetName);
    return inst;
}

Camera3D* CreateCamera(Node* parent, const std::string& name)
{
    Camera3D* cam = parent->create_child<Camera3D>(name);
    cam->set_perspective(60.f, 0.1f, 1000.f);
    return cam;
}

PointLight* CreatePointLight(Node* parent, const std::string& name)
{
    return parent->create_child<PointLight>(name);
}

SpotLight* CreateSpotLight(Node* parent, const std::string& name)
{
    return parent->create_child<SpotLight>(name);
}

bool SaveScene(Scene& scene, const std::string& path)
{
    Camera3D* activeCamera = scene.get_active_camera();

    json root;
    root["nodes"] = json::array();
    for (Node* child : scene.root().get_children())
    {
        json childJson;
        SaveNode(child, childJson, activeCamera);
        if (!childJson.empty()) root["nodes"].push_back(childJson);
    }

    std::ofstream f(path);
    if (!f.is_open()) return false;
    f << root.dump(4);
    return true;
}

bool LoadScene(Scene& scene, const std::string& path)
{
    std::ifstream f(path);
    if (!f.is_open()) return false;

    json root;
    try
    {
        f >> root;
    }
    catch (const json::parse_error&)
    {
        return false;
    }

    if (!root.contains("nodes") || !root["nodes"].is_array()) return false;
    for (const json& nodeJson : root["nodes"])
        LoadNode(nodeJson, &scene.root(), scene);
    return true;
}

Node* CloneNode(Node* source, Node* newParent, Scene& scene)
{
    json j;
    SaveNode(source, j, nullptr); // never carry "active_camera" over to a clone, even of the active camera itself
    if (j.empty()) return nullptr;
    return LoadNode(j, newParent, scene);
}
