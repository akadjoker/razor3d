#pragma once

#include "scene/Material.hpp"
#include <coregl/gl_framebuffer.hpp>
#include <coregl/gl_renderbuffer.hpp>
#include <coregl/gl_texture.hpp>

// A Material that reflects its actual surroundings via a live environment
// cubemap, instead of the base class's flat lit/unlit look. Construct one
// explicitly wherever you'd otherwise make a plain Material — same idea as
// three.js picking `MeshStandardMaterial({envMap})` over `MeshBasicMaterial`
// at construction time, not a flag every Material carries regardless of
// whether it uses it.
//
// SceneRenderer::capture_reflective_materials() renders 6 faces of the
// scene into env_cubemap once per frame for every ReflectiveMaterial
// actually in use, centered at the world position of whichever MeshInstance
// is using it (the first one found, if several share the material — a
// single shared environment probe per material, same tradeoff real engines
// make for reflection probes). draw_view's forward loop switches to a
// dedicated shader for items using a ReflectiveMaterial, sampling
// env_cubemap via reflect(viewDir, normal) blended with the normal albedo
// by `reflectivity`. Any existing MeshInstance becomes reflective just by
// having one of these assigned instead of a plain Material — no new node
// class needed.
class ReflectiveMaterial : public Material
{
public:
    static constexpr MaterialKind Kind = MaterialKind::Reflective;

    ReflectiveMaterial() { kind = Kind; }
    explicit ReflectiveMaterial(const Vec3& color) : Material(color) { kind = Kind; }

    float reflectivity = 0.6f;
    int env_face_size = 128; // cubemap face resolution — a blurry environment probe, not a mirror

    // GPU-side capture target — lazily built by SceneRenderer the first
    // time this material is seen on a reflective pass; game code never
    // touches these directly.
    bool env_gpu_ready = false;
    gl::FrameBuffer env_fbo;
    gl::Texture env_cubemap;
    gl::RenderBuffer env_depth;
};
