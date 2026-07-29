#pragma once

#include "scene/Math.hpp"
#include <vector>

namespace gl
{
class Texture;
}

// Which concrete Material subclass this is — a lightweight substitute for
// RTTI/dynamic_cast, same "type tag + as<T>()" idiom Node already uses
// (see Node::is_a/as<T>() in Node.hpp) rather than pulling in full
// polymorphic dispatch for what's still fundamentally a plain data bag.
enum class MaterialKind
{
    Basic,
    Reflective,
    PBR,
};

// Surface appearance for the built-in forward pass. Plain data: the
// SceneRenderer reads it and sets the shader state — a Material never
// touches GL itself. Pointers are non-owning (textures usually come from
// the AssetManager).
//
// Distinct shading behaviors are distinct SUBCLASSES (see
// ReflectiveMaterial.hpp), each constructed explicitly and carrying only
// the extra data/GPU resources its own behavior needs — matching three.js
// (`new THREE.Mesh(geometry, new THREE.MeshStandardMaterial({envMap...}))`
// picks the material's class at construction) rather than one universal
// class every material pays for regardless of what it uses.
class Material
{
public:
    Material() = default;
    explicit Material(const Vec3& color) : base_color(color) {}
    virtual ~Material() = default; // subclasses own real GPU resources — see ReflectiveMaterial

    MaterialKind kind = MaterialKind::Basic;
    template <typename T> T* as() { return kind == T::Kind ? static_cast<T*>(this) : nullptr; }
    template <typename T> const T* as() const
    {
        return kind == T::Kind ? static_cast<const T*>(this) : nullptr;
    }

    Vec3 base_color = Vec3(1.f, 1.f, 1.f); // multiplied with the diffuse map
    gl::Texture* diffuse = nullptr;        // null = plain base_color
    // detail map: tiled `detail_scale` times over the uv and multiplied in
    // (mid-gray = neutral) — close-up texture for terrain
    gl::Texture* detail = nullptr;
    float detail_scale = 40.f;

    // baked lightmap (sampled via uv2, additive on top of direct lighting)
    // for regular (non-BSP) meshes — independent of `detail`/`lightmapped`,
    // which are BSP's own separate mechanism (BSP reuses `detail` as its
    // lightmap slot; don't conflate the two paths).
    gl::Texture* lightmap = nullptr;

    bool double_sided = false; // disables backface culling for this item
    bool unlit = false;        // skip lighting: output the flat color/texture
    bool lightmapped = false;  // BSP: modulate diffuse * detail using uv2

    // BSP shader-script surfaces (surfaceparm trans / a non-opaque
    // blendFunc stage — see BSPLoader.cpp's shaderInfoMap): drawn in a
    // second, blended pass with depth write off instead of the normal
    // opaque pass. `additive` picks GL_ONE/GL_ONE instead of
    // SRC_ALPHA/ONE_MINUS_SRC_ALPHA (flames/glows vs glass/fences).
    bool blend = false;
    bool additive = false;

    // BSP shader-script "animMap <fps> <frame1> <frame2> ..." (torches,
    // conduits, ...) — see BSPLoader.cpp's shaderInfoMap. Empty = not
    // animated; `diffuse` is just the current frame, swapped in place by
    // update_material_animations() below instead of a separate "which
    // frame" field the renderer would need to know about.
    std::vector<gl::Texture*> anim_frames;
    float anim_fps = 0.f;

    float specular = 0.f; // 0 = matte; blinn-phong strength
    float shininess = 32.f;
};

// Advances every animated material's `diffuse` to whatever frame
// `totalTimeSeconds` lands on. Call once per frame with a running clock
// (not dt — frame selection needs the absolute elapsed time, not a delta)
// for each material list that might contain animated ones, e.g.
// update_material_animations(bspInstance->get_materials(), appTime).
inline void update_material_animations(const std::vector<Material*>& materials, float totalTimeSeconds)
{
    for (Material* m : materials)
    {
        if (!m || m->anim_frames.empty() || m->anim_fps <= 0.f) continue;
        int frameCount = (int)m->anim_frames.size();
        int idx = (int)(totalTimeSeconds * m->anim_fps) % frameCount;
        if (idx < 0) idx += frameCount;
        m->diffuse = m->anim_frames[idx];
    }
}
