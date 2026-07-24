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

using json = nlohmann::json;

namespace
{
int g_nextAssetId = 0;

std::string UniqueAssetName(const std::string& base)
{
    return "editor_" + base + "_" + std::to_string(g_nextAssetId++);
}

Mesh* CreatePrimitiveMesh(PrimitiveType type, const std::string& assetName, const json* dims)
{
    assets::AssetManager& assets = assets::AssetManager::instance();
    switch (type)
    {
        case PrimitiveType::Cube:
        {
            float sx = dims ? dims->value("sx", 1.f) : 1.f;
            float sy = dims ? dims->value("sy", 1.f) : 1.f;
            float sz = dims ? dims->value("sz", 1.f) : 1.f;
            return assets.createCube(assetName.c_str(), sx, sy, sz);
        }
        case PrimitiveType::Sphere:
        {
            float radius = dims ? dims->value("radius", 0.5f) : 0.5f;
            return assets.createSphere(assetName.c_str(), radius);
        }
        case PrimitiveType::Plane:
        {
            float width = dims ? dims->value("width", 2.f) : 2.f;
            float depth = dims ? dims->value("depth", 2.f) : 2.f;
            return assets.createPlane(assetName.c_str(), width, depth);
        }
        case PrimitiveType::Cylinder:
        {
            float radius = dims ? dims->value("radius", 0.5f) : 0.5f;
            float height = dims ? dims->value("height", 1.f) : 1.f;
            return assets.createCylinder(assetName.c_str(), radius, height);
        }
        case PrimitiveType::Cone:
        {
            float radius = dims ? dims->value("radius", 0.5f) : 0.5f;
            float height = dims ? dims->value("height", 1.f) : 1.f;
            return assets.createCone(assetName.c_str(), radius, height);
        }
        case PrimitiveType::Capsule:
        {
            float radius = dims ? dims->value("radius", 0.4f) : 0.4f;
            float height = dims ? dims->value("height", 1.f) : 1.f;
            return assets.createCapsule(assetName.c_str(), radius, height);
        }
        case PrimitiveType::Torus:
        {
            float majorRadius = dims ? dims->value("major_radius", 0.5f) : 0.5f;
            float minorRadius = dims ? dims->value("minor_radius", 0.2f) : 0.2f;
            return assets.createTorus(assetName.c_str(), majorRadius, minorRadius);
        }
    }
    return nullptr;
}

void SaveNode(Node* node, json& out, Camera3D* activeCamera)
{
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
        }
        else
        {
            out["primitive"] = mi->get_primitive_name();
            const std::vector<Material*>& mats = mi->get_materials();
            if (!mats.empty() && mats[0])
            {
                Material* mat = mats[0];
                out["material"]["color"] = {mat->base_color.x, mat->base_color.y, mat->base_color.z};
                out["material"]["double_sided"] = mat->double_sided;
                out["material"]["unlit"] = mat->unlit;
                if (mat->kind == MaterialKind::Reflective)
                {
                    out["material"]["kind"] = "reflective";
                    out["material"]["reflectivity"] = static_cast<ReflectiveMaterial*>(mat)->reflectivity;
                }
                else if (mat->kind == MaterialKind::PBR)
                {
                    PBRMaterial* pbr = static_cast<PBRMaterial*>(mat);
                    out["material"]["kind"] = "pbr";
                    out["material"]["metallic"] = pbr->metallic;
                    out["material"]["roughness"] = pbr->roughness;
                }
            }
        }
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

Vec3 ReadVec3(const json& j, const char* key, const Vec3& def)
{
    if (!j.contains(key) || !j[key].is_array() || j[key].size() != 3) return def;
    return Vec3(j[key][0].get<float>(), j[key][1].get<float>(), j[key][2].get<float>());
}

Node* LoadNode(const json& j, Node* parent, Scene& scene)
{
    std::string name = j.value("name", std::string("Node"));
    std::string type = j.value("type", std::string("node3d"));

    Node3D* node = nullptr;
    if (type == "mesh" && j.contains("asset"))
    {
        MeshInstance* mi = CreateAssetMeshInstance(parent, name, j["asset"].get<std::string>());
        if (mi) mi->cast_shadow = j.value("cast_shadow", true);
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

        MeshInstance* mi = CreatePrimitiveMeshInstance(parent, prim, name);
        mi->cast_shadow = j.value("cast_shadow", true);
        if (j.contains("material"))
        {
            const json& mj = j["material"];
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
            mi->set_material(mat);
        }
        node = mi;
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
    }
    return "cube";
}

MeshInstance* CreatePrimitiveMeshInstance(Node* parent, PrimitiveType type, const std::string& name)
{
    std::string assetName = UniqueAssetName(name);
    Mesh* mesh = CreatePrimitiveMesh(type, assetName, nullptr);
    if (!mesh) return nullptr;
    mesh->upload();

    MeshInstance* inst = parent->create_child<MeshInstance>(name);
    inst->set_mesh(mesh);
    inst->set_primitive_name(PrimitiveTypeName(type));
    return inst;
}

MeshInstance* CreateAssetMeshInstance(Node* parent, const std::string& name, const std::string& assetName)
{
    Mesh* mesh = assets::AssetManager::instance().getMesh(assetName.c_str());
    if (!mesh) return nullptr;

    MeshInstance* inst = parent->create_child<MeshInstance>(name);
    inst->set_mesh(mesh);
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
