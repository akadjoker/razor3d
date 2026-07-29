#pragma once

#include "scene/Math.hpp"
#include <coregl/gl_buffer.hpp>
#include <coregl/gl_vertex_array.hpp>
#include <utility>
#include <vector>

class Material;
namespace gl
{
class Texture;
}

struct MeshVertex
{
    Vec3 position;
    Vec3 normal;
    Vec4 tangent; // w = handedness (+1/-1)
    Vec2 uv;
};

// A slice of the mesh with its material slot (multi-material meshes).
// first_index/index_count address the index buffer; the renderer draws each
// surface as one ranged DrawIndexed.
struct Surface
{
    u32 first_index = 0;
    u32 index_count = 0;
    int material_slot = 0;
    BoundingBox bounds;
};

class Mesh
{
public:
    Mesh() = default;
    ~Mesh();
    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;

    // ── CPU-side construction ──
    void set_data(const MeshVertex* verts, u32 vcount, const u16* indices, u32 icount);
    void set_data(const MeshVertex* verts, u32 vcount, const u32* indices,
                  u32 icount); // u32: big meshes (>65k verts, e.g. Sponza)
    void add_surface(u32 first_index, u32 index_count, int material_slot = 0);
    void add_surface(u32 first_index, u32 index_count, int material_slot,
                     const BoundingBox& bounds);
    void compute_normals();
    void compute_tangents();
    void compute_bounds();

    // Modify a surface's vertices in-place. Only works while CPU data is still
    // resident (i.e. before free_cpu()). Re-uploads the VBO if the mesh has
    // already been uploaded.
    void transform_surface(int surfaceIndex, const Mat4& transform);
    void scale_surface(int surfaceIndex, const Vec3& scale, const Vec3& pivot);
    void remove_surface(int surfaceIndex); // sets index_count to 0

    // Debug aid for picking which surface to hand to transform_surface/
    // scale_surface/remove_surface before any raycast-based picking exists.
    // Logs index/material_slot/vertex count/world bounds for every surface
    // — e.g. bounds.min.y close to 0 across a wide x/z span is almost
    // always the floor. Pair with SceneRenderer::set_debug_surface_index()
    // to draw a box around one surface by that same index — no material or
    // shader involved, just line geometry.
    void dump_surfaces(const char* meshName = "") const;

    // Optional lightmap UVs: separate VBO (Vec2 per vertex, same count as
    // vertices). Only BSP meshes use this — other meshes stay unchanged.
    void set_lightmap_uvs(const Vec2* uvs, u32 count);
    bool has_lightmap_uvs() const { return m_has_lightmap_uvs; }
    const std::vector<Vec2>& lightmap_uvs() const { return m_lightmapUVs; } // for save

    // ── GPU ──
    void upload();         // builds the GL buffers/VAO from the CPU data
    void upload_dynamic(); // same but with DYNAMIC_DRAW usage (for deformable terrain)
    void free_cpu();       // drops the CPU copy (GPU side stays)
    void release_gpu();    // frees the GL objects (call while the context lives)
    bool is_uploaded() const { return m_uploaded; }

    // ── Dynamic updates (mesh must be uploaded_dynamic) ──
    // Re-uploads the index buffer from the caller's data (icount indices,
    // must fit the allocation). Used by LOD terrain rebuilding its IBO.
    void update_indices(const u32* indices, u32 icount);
    // Re-uploads the vertex buffer from the caller's data (vcount vertices,
    // must fit the allocation). Used by LOD terrain edits and particles.
    void update_vertices(const MeshVertex* verts, u32 vcount);
    // Sets the first surface's index_count for dynamic IBO meshes (LOD terrain).
    void set_dynamic_index_count(u32 icount);

    // ── read access for the renderer ──
    gl::VertexArray& vao() { return m_vao; }
    const std::vector<Surface>& surfaces() const { return m_surfaces; }
    const std::vector<MeshVertex>& vertices() const { return m_vertices; } // for save
    const std::vector<u32>& indices() const { return m_indices; }          // for save
    const BoundingBox& bounds() const { return m_bounds; }
    u32 vertex_count() const { return (u32)m_vertices.size(); }
    u32 index_count() const { return (u32)m_indices.size(); }

    // real, ready-to-use Material* built by the loader (MeshLoader::load)
    // from whatever the file's MATS chunk recorded — textures already
    // loaded via AssetManager. Owned by the Mesh (freed in ~Mesh()); index
    // i matches Surface::material_slot exactly. MeshInstance::set_mesh()
    // copies this in as the default, so `instance->set_mesh(mesh)` alone
    // is already correctly textured — no per-app material-building loop.
    const std::vector<Material*>& materials() const { return m_materials; }
    void set_owned_materials(std::vector<Material*> mats) { m_materials = std::move(mats); }

    bool set_material_texture(int slot, gl::Texture* tex);
    Material* get_material(int slot) const
    {
        return (slot >= 0 && slot < (int)m_materials.size()) ? m_materials[(size_t)slot] : nullptr;
    }


private:
    std::vector<MeshVertex> m_vertices;
    std::vector<u32> m_indices; // always u32 (uploaded as a 32-bit IB)
    std::vector<Surface> m_surfaces;
    std::vector<Material*> m_materials; // owned
    BoundingBox m_bounds;

    gl::Buffer m_vbo;
    gl::Buffer m_ibo;
    gl::VertexArray m_vao;
    bool m_uploaded = false;
    bool m_dynamic = false;

    // lightmap UVs (optional, only BSP meshes)
    gl::Buffer m_uv2_vbo;
    bool m_has_lightmap_uvs = false;
    std::vector<Vec2> m_lightmapUVs; // CPU copy, kept for save() round-tripping
};
