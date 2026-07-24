#pragma once

#include "scene/Math.hpp"
#include "scene/Node.hpp"
#include <unordered_map>
#include <vector>

namespace gl
{
class VertexArray;
class Texture;
} // namespace gl
class Material;
class Camera3D;
class Mesh;
class MeshInstance;
class SceneOctree;

struct RenderItem
{
    gl::VertexArray* vao = nullptr;
    u32 first_index = 0;
    u32 index_count = 0;
    Material* material = nullptr;
    Mat4 world;
    const Mat4* skin_palette = nullptr; // bone matrices; null = static geometry
    u32 skin_count = 0;
};

// A scene organized BY material, not a flat traversal-order list sorted
// afterward — see Scene::collect_grouped(). Every item in `items` shares
// `material`, so a renderer decides shading (which shader, which
// textures/uniforms) exactly once per group instead of re-checking per
// item.
struct MaterialGroup
{
    Material* material = nullptr;
    std::vector<RenderItem> items;
};

class Scene
{
public:
    Scene();
    ~Scene();
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    Node& root() { return *m_root; }

    // lifecycle fan-out over the whole tree
    void ready();
    void update(float dt);

    // ── scene-owned resources ──
    // Meshes and materials created here belong to the scene: no naked new in
    // game code, and one release_gpu() call frees every GL object (owned
    // meshes + node GPU sides like water targets). Textures live in the
    // AssetManager, not here. Call release_gpu() before the GL context dies;
    // the destructor only frees CPU memory.
    Mesh* create_mesh();
    Material* create_material();
    Material* create_material(float r, float g, float b);
    // Adopts an already-constructed Material SUBCLASS (e.g. `new
    // ReflectiveMaterial(...)`, matching three.js's "pick the material
    // class at construction" pattern — create_material() above only ever
    // makes a plain base Material) into the scene's cleanup list; returns
    // the same pointer for a fluent `scene.own_material(new
    // ReflectiveMaterial(...))` call. Material's virtual destructor makes
    // deleting it correctly through the base Material* this is stored as
    // safe.
    template <typename T> T* own_material(T* m)
    {
        m_materials.push_back(m);
        return m;
    }
    void release_gpu();

    // Destroys the whole node tree plus every scene-owned Mesh/Material and
    // starts a fresh empty root — for switching to a different scene without
    // leaking the previous one's content. GPU objects must already be
    // released (release_gpu()) before this if the scene had any.
    void clear();

    // ── cameras ──
    // Cameras are ordinary nodes in the tree; the scene tracks which one is
    // the ACTIVE one (the main view). Other cameras stay available for extra
    // views — minimap, mirrors, split-screen — each rendered by its own pass
    // over the same collected items.
    void set_active_camera(Camera3D* cam) { m_active_camera = cam; }
    // null when none was set or the node has since left the tree
    Camera3D* get_active_camera();
    Camera3D* find_camera(const std::string& name);    // tree search by name
    void collect_cameras(std::vector<Camera3D*>& out); // every camera in the tree

    // Appends one RenderItem per visible surface. With a frustum, each
    // surface's bounds are transformed to world space and tested — surfaces
    // outside the view are skipped (per-surface culling: one huge mesh with
    // many surfaces still culls piecewise). Null frustum = collect everything.
    // shadowCastersOnly additionally skips any MeshInstance with
    // cast_shadow == false — pass true from a shadow-map collection pass.
    void collect(std::vector<RenderItem>& out, const Frustum* frustum = nullptr, bool shadowCastersOnly = false);

    // Same as above, but when both frustum and octree are non-null the octree
    // supplies the candidate MeshInstance list instead of walking the whole
    // Node tree — see SceneOctree.hpp. Falls back to the tree walk otherwise.
    void collect(std::vector<RenderItem>& out, const Frustum* frustum, const SceneOctree* octree,
                bool shadowCastersOnly = false);

    // Same traversal/culling as collect() above, but items land directly in
    // their material's own MaterialGroup as they're discovered — grouping
    // is the collection's own output shape, not a sort pass a caller runs
    // afterward. `out` is cleared first; groups (and their `items`) are
    // reused/regrown across calls like collect()'s `out` already is.
    void collect_grouped(std::vector<MaterialGroup>& out, const Frustum* frustum = nullptr);
    void collect_grouped(std::vector<MaterialGroup>& out, const Frustum* frustum,
                         const SceneOctree* octree);

    void collect_bsp(std::vector<class BspInstance*>& out);
    void collect_bsp_entities(std::vector<class BspEntityInstance*>& out);

private:
    void collect_node(Node* node, std::vector<RenderItem>& out, const Frustum* frustum, bool shadowCastersOnly);
    void collect_instance(MeshInstance* mi, std::vector<RenderItem>& out, const Frustum* frustum,
                          bool shadowCastersOnly);
    void collect_surface(MeshInstance* mi, u32 surfaceIndex, std::vector<RenderItem>& out);
    void collect_cameras_node(Node* node, std::vector<Camera3D*>& out);

    // grouped-collection counterparts — same traversal/culling, different
    // sink (a material's MaterialGroup instead of a flat vector); `index`
    // maps Material* -> that material's slot in `out`, scratch for one
    // collect_grouped() call
    void collect_node_grouped(Node* node, std::vector<MaterialGroup>& out,
                              std::unordered_map<Material*, size_t>& index, const Frustum* frustum);
    void collect_instance_grouped(MeshInstance* mi, std::vector<MaterialGroup>& out,
                                  std::unordered_map<Material*, size_t>& index, const Frustum* frustum);
    void collect_surface_grouped(MeshInstance* mi, u32 surfaceIndex, std::vector<MaterialGroup>& out,
                                 std::unordered_map<Material*, size_t>& index);

    Node* m_root;
    Camera3D* m_active_camera = nullptr;
    std::vector<Mesh*> m_meshes;
    std::vector<Material*> m_materials;
};
